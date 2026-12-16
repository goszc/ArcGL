#!/usr/bin/env python3
"""Controlled paired headless A/B matrix runner for ArcGL (standard library only).

Runs a balanced, seed-reproducible schedule of separate hidden-window Minecraft
launches through ``tools/run_benchmark.py`` (one measured run per JVM launch),
switching only the isolated Prism ``ArcGL Lab`` instance between four variants:

  A  native OpenGL provider (no ArcGL): no -Dorg.lwjgl.opengl.libname in JvmArgs
  B  ArcGL provider in safe/pass-through mode: safe_mode=1, no workaround/flags
  C  ArcGL verified correctness workaround enabled, experimental flags off
  D  variant C plus exactly one configurable experimental performance flag

Variant switching is application-local and reversible: it edits only
``<lab instance>/instance.cfg`` JVM args (preserving all other arguments,
including headless/anti-throttle options) and a complete ``arcgl.cfg`` next to
the selected DLL. Original files are backed up before the first edit and are
restored byte-for-byte in ``finally``. Original Minecraft/Prism instances are
never touched. No session token is ever printed or written to the manifest.

The planned schedule (seed, blocks, launches) is persisted BEFORE the first
launch, and the manifest is rewritten atomically after every attempt so that
invalid/excluded runs and reasons survive crashes or interruptions.

Requires: Python 3.13 stdlib, tools/run_benchmark.py, tools/arcgl_diag.py,
ArcGL Diagnostics mod deployed in the isolated ``ArcGL Lab`` instance.

Exit codes:
  0  all scheduled launches completed, were valid, and lab config restored
  2  matrix completed with one or more excluded/failed/not-run launches
  3  fatal runner/cleanup error, zero valid launches, or lab restore failure
  4  invalid arguments, unsafe/non-lab path, active game session or bad config
  130 interrupted (lab config restored when possible)
"""
from __future__ import annotations

import argparse
import datetime as dt
import hashlib
import json
import math
import os
import random
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any, Mapping, Sequence

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import arcgl_diag  # type: ignore  # noqa: E402  local stdlib-only client
import run_benchmark as rb  # type: ignore  # noqa: E402  reuse launch/readiness workflow

SCHEMA_MANIFEST = "arcgl.ab.matrix.v1"
SCHEMA_SCHEDULE = "arcgl.ab.schedule.v1"
RUNNER_SCHEMA = "arcgl.benchmark.run.v1"
RESULT_SCHEMA = "arcgl.benchmark.result.v1"
TOOL_NAME = "run_ab_matrix.py"
TOOL_VERSION = "1.0.0"

LAB_INSTANCE_NAME = "ArcGL Lab"
LIBNAME_PREFIX = "-Dorg.lwjgl.opengl.libname="
CFG_KEYS = (
    "safe_mode",
    "profiling",
    "state_cache",
    "framebuffer_clear_workaround",
    "indirect_draw_workaround",
    "shader_cache",
    "experimental",
    "profile",
    "log_file",
    "stats_file",
)
EXPERIMENTAL_FLAG_KEYS = (
    "indirect_draw_workaround",
    "state_cache",
    "shader_cache",
    "experimental",
)
VARIANTS = ("A", "B", "C", "D")
PROVIDER_VARIANTS = ("B", "C", "D")

# Built-in variant-D mapping (name -> arcgl.cfg key/value). Extend or override
# with --d-flag-map JSON; D always enables exactly one of EXPERIMENTAL_FLAG_KEYS.
D_FLAG_MAP: dict[str, dict[str, str]] = {
    "indirect_draw_workaround": {
        "key": "indirect_draw_workaround",
        "value": "1",
        "description": "ArcGL indirect draw workaround (off by default; see issue #3).",
    },
    "state_cache": {
        "key": "state_cache",
        "value": "1",
        "description": "ArcGL state cache (fail-open; see issue #6).",
    },
    "shader_cache": {
        "key": "shader_cache",
        "value": "1",
        "description": "ArcGL shader/program cache (see issue #11).",
    },
    "experimental": {
        "key": "experimental",
        "value": "1",
        "description": "ArcGL experimental feature gate.",
    },
}

DEFAULT_CAMERA = {"x": -2.4, "y": 110.0, "z": 244.9, "yaw": 180.0, "pitch": 15.0}
STATIC_CAMERA_SCENARIOS = frozenset(
    {
        "static_terrain",
        "large_lod",
        "dense_forest",
        "mountains",
        "water",
        "cold_cache",
        "warm_cache",
        "stability",
    }
)
DEFAULT_EXPECTED_SETTINGS = {
    "render_distance_chunks": 8,
    "effective_render_distance_chunks": 8,
    "simulation_distance_chunks": 8,
    "framerate_limit": 260,
    "vsync": False,
    "fullscreen_option": False,
}
DEFAULT_EXPECTED_RESOLUTION = "1280x720"
DEFAULT_SETTLE_SECONDS = 20.0
DEFAULT_WARMUP_MS = 5000
DEFAULT_DURATION_MS = 40000
MIN_PROTOCOL_DURATION_MS = 30000
MAX_API_DURATION_MS = 3600000
DEFAULT_BLOCKS = 3
DEFAULT_LAUNCH_TIMEOUT_S = 180.0
DEFAULT_CLEANUP_TIMEOUT_S = 30.0
DEFAULT_MAX_CONSECUTIVE_FAILURES = 2
CAMERA_POS_TOL = 0.02
CAMERA_ROT_TOL = 0.05

EXIT_OK = 0
EXIT_PARTIAL = 2
EXIT_FATAL = 3
EXIT_USAGE = 4
EXIT_INTERRUPTED = 130

TAG_RE = re.compile(r"^[A-Za-z0-9_.-]{1,32}$")
RESOLUTION_RE = re.compile(r"^(\d{2,5})x(\d{2,5})$")
SOFTWARE_MARKERS = rb.SOFTWARE_MARKERS


class UsageError(Exception):
    """Invalid arguments or unsafe local configuration (exit code 4)."""


class FatalMatrixError(Exception):
    """Fatal runtime/cleanup error (exit code 3)."""


class _ArgumentParser(argparse.ArgumentParser):
    def error(self, message: str) -> None:  # pragma: no cover - exercised via CLI
        self.print_usage(sys.stderr)
        self.exit(EXIT_USAGE, f"{self.prog}: error: {message}\n")


# ---------------------------------------------------------------------------
# Generic helpers
# ---------------------------------------------------------------------------


def utc_now() -> str:
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def sha256_text(text: str) -> str:
    return hashlib.sha256(text.encode("utf-8")).hexdigest()


def sha256_file(path: Path) -> str:
    h = hashlib.sha256()
    with path.open("rb") as fh:
        for chunk in iter(lambda: fh.read(1024 * 1024), b""):
            h.update(chunk)
    return h.hexdigest()


def write_text_atomic(path: Path, text: str) -> None:
    path.parent.mkdir(parents=True, exist_ok=True)
    tmp = path.with_name(path.name + ".tmp")
    tmp.write_text(text, encoding="utf-8", newline="")
    os.replace(tmp, path)


def write_json_atomic(path: Path, payload: Any) -> None:
    write_text_atomic(path, json.dumps(payload, indent=2, ensure_ascii=False, allow_nan=False) + "\n")


def is_number(value: Any) -> bool:
    return isinstance(value, (int, float)) and not isinstance(value, bool) and math.isfinite(float(value))


def hidden_subprocess_kwargs() -> dict[str, Any]:
    kwargs: dict[str, Any] = {}
    if os.name == "nt":
        si = subprocess.STARTUPINFO()
        si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
        si.wShowWindow = 0  # SW_HIDE
        kwargs["startupinfo"] = si
        kwargs["creationflags"] = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    return kwargs


def default_prism_exe() -> Path:
    candidates = [rb.default_prism_exe()]
    appdata = os.environ.get("APPDATA")
    if appdata:
        candidates.append(Path(appdata) / "PrismLauncher" / "prismlauncher.exe")
    for candidate in candidates:
        if candidate.exists():
            return candidate
    return candidates[0]


def pid_alive(pid: int) -> bool:
    if not isinstance(pid, int) or pid <= 0:
        return False
    if os.name == "nt":
        try:
            proc = subprocess.run(
                ["tasklist", "/FI", f"PID eq {pid}", "/NH", "/FO", "CSV"],
                capture_output=True,
                text=True,
                timeout=10,
                **hidden_subprocess_kwargs(),
            )
        except Exception:  # noqa: BLE001
            return False
        if proc.returncode != 0:
            return False
        return f'"{pid}"' in proc.stdout
    try:
        os.kill(pid, 0)
        return True
    except OSError:
        return False


def kill_pid_tree(pid: int) -> bool:
    if not isinstance(pid, int) or pid <= 0:
        return False
    if os.name == "nt":
        try:
            proc = subprocess.run(
                ["taskkill", "/PID", str(pid), "/T", "/F"],
                capture_output=True,
                text=True,
                timeout=15,
                **hidden_subprocess_kwargs(),
            )
            return proc.returncode == 0
        except Exception:  # noqa: BLE001
            return False
    try:
        os.kill(pid, 15)
        return True
    except OSError:
        return False


# ---------------------------------------------------------------------------
# Lab safety and QSettings/instance.cfg manipulation
# ---------------------------------------------------------------------------


def assert_lab_instance_dir(path: Path) -> Path:
    """Accept only an isolated ``instances/ArcGL Lab`` directory."""
    resolved = Path(os.path.abspath(str(path)))
    if resolved.name.lower() != LAB_INSTANCE_NAME.lower() or resolved.parent.name.lower() != "instances":
        raise UsageError(
            f"refusing to operate on non-lab instance path {resolved}: a variant matrix may only modify "
            f"the isolated '{LAB_INSTANCE_NAME}' instance under an 'instances' directory"
        )
    if resolved.exists() and resolved.is_symlink():
        raise UsageError(f"refusing symlinked lab instance directory: {resolved}")
    if not resolved.is_dir():
        raise UsageError(f"lab instance directory not found: {resolved}")
    return resolved


def qsettings_unquote(raw: str | None) -> str:
    if raw is None:
        return ""
    value = raw.strip()
    if len(value) >= 2 and value.startswith('"') and value.endswith('"'):
        inner = value[1:-1]
        out: list[str] = []
        i = 0
        while i < len(inner):
            ch = inner[i]
            if ch == "\\" and i + 1 < len(inner):
                nxt = inner[i + 1]
                if nxt in ('"', "\\"):
                    out.append(nxt)
                    i += 2
                    continue
            out.append(ch)
            i += 1
        return "".join(out)
    return value


def qsettings_quote(value: str) -> str:
    if value is None or value == "":
        return ""
    escaped = value.replace("\\", "\\\\").replace('"', '\\"')
    return '"' + escaped + '"'


def split_command_line_tokens(value: str | None) -> list[str]:
    tokens: list[str] = []
    if not value:
        return tokens
    buf: list[str] = []
    in_quotes = False
    has_token = False
    i = 0
    while i < len(value):
        ch = value[i]
        if ch == '"':
            in_quotes = not in_quotes
            has_token = True
            i += 1
            continue
        if not in_quotes and ch.isspace():
            if has_token:
                tokens.append("".join(buf))
                buf = []
                has_token = False
            i += 1
            continue
        if ch == "\\" and i + 1 < len(value) and value[i + 1] == '"':
            buf.append('"')
            i += 2
            has_token = True
            continue
        buf.append(ch)
        has_token = True
        i += 1
    if has_token:
        tokens.append("".join(buf))
    return tokens


def join_command_line_tokens(tokens: Sequence[str]) -> str:
    out: list[str] = []
    for token in tokens:
        if token is None or token == "":
            continue
        if any(ch.isspace() for ch in token) or '"' in token:
            escaped = token.replace("\\", "\\\\").replace('"', '\\"')
            out.append('"' + escaped + '"')
        else:
            out.append(token)
    return " ".join(out)


def _split_cfg_lines(text: str) -> tuple[list[str], str, bool]:
    eol = "\r\n"
    if "\r\n" in text:
        eol = "\r\n"
    elif "\n" in text:
        eol = "\n"
    trailing = text.endswith("\n")
    lines: list[str] = []
    if text:
        lines = re.split(r"\r\n|\n|\r", text)
        if trailing and lines and lines[-1] == "":
            lines.pop()
    return lines, eol, trailing


def get_instance_cfg_general_value(text: str, key: str) -> tuple[bool, str | None]:
    """Return (found, raw_value) for a key inside the [General] section."""
    in_general = False
    saw_general = False
    for line in re.split(r"\r\n|\n|\r", text):
        trimmed = line.strip()
        section = re.match(r"^\[(.+)\]$", trimmed)
        if section:
            if section.group(1) == "General":
                in_general = True
                saw_general = True
            elif saw_general:
                break
            continue
        match = re.match(r"^\s*([^=]+?)=(.*)$", line)
        if match and in_general and match.group(1).strip() == key:
            return True, match.group(2)
    return False, None


def get_instance_cfg_jvm_args(text: str) -> str:
    found, raw = get_instance_cfg_general_value(text, "JvmArgs")
    return qsettings_unquote(raw) if found else ""


def update_instance_cfg_text(
    text: str,
    libname_dll: str | None,
    *,
    set_override_java_args: bool = True,
    raster_election: bool = False,
    transitioning: bool = False,
) -> str:
    """Update [General] JvmArgs exactly like scripts/prism_lab_common.ps1.

    All other JVM arguments (headless/anti-throttle properties) and all other
    lines are preserved. Only tokens starting with
    ``-Dorg.lwjgl.opengl.libname=`` are replaced/removed.
    """
    lines, eol, trailing = _split_cfg_lines(text)
    general_start = -1
    for i, line in enumerate(lines):
        if line.strip() == "[General]":
            general_start = i
            break
    if general_start < 0:
        lines.insert(0, "[General]")
        general_start = 0
    general_end = len(lines)
    for i in range(general_start + 1, len(lines)):
        if re.match(r"^\[.+\]$", lines[i].strip()):
            general_end = i
            break
    jvm_index = -1
    override_index = -1
    jvm_raw = ""
    for i in range(general_start + 1, general_end):
        match = re.match(r"^\s*([^=]+?)=(.*)$", lines[i])
        if not match:
            continue
        key = match.group(1).strip()
        if key == "JvmArgs":
            jvm_index = i
            jvm_raw = match.group(2)
        elif key == "OverrideJavaArgs":
            override_index = i
    current_value = qsettings_unquote(jvm_raw)
    new_tokens = [tok for tok in split_command_line_tokens(current_value) if not tok.startswith(LIBNAME_PREFIX)]
    if libname_dll:
        # Callers may pass either the raw DLL path or a full -D... argument
        # (variant_def["jvm_libname_arg"]). Normalize so the prefix is emitted
        # exactly once.
        raw_dll = libname_dll[len(LIBNAME_PREFIX):] if libname_dll.startswith(LIBNAME_PREFIX) else libname_dll
        if not raw_dll.strip():
            raise UsageError("libname DLL path must not be empty")
        new_tokens.append(LIBNAME_PREFIX + raw_dll)
    if any(tok.startswith("-Darcgl.experimental.rasterElection") for tok in new_tokens):
        if not transitioning:
            raise UsageError("remove preexisting rasterElection override before matrix")
        new_tokens.remove("-Darcgl.experimental.rasterElection=true")
    if raster_election:
        new_tokens.append("-Darcgl.experimental.rasterElection=true")
    new_value = join_command_line_tokens(new_tokens)
    new_jvm_line = "JvmArgs=" + qsettings_quote(new_value)
    if jvm_index >= 0:
        lines[jvm_index] = new_jvm_line
    else:
        lines.insert(general_end, new_jvm_line)
        general_end += 1
    if set_override_java_args:
        if override_index >= 0:
            lines[override_index] = "OverrideJavaArgs=true"
        else:
            lines.insert(general_end, "OverrideJavaArgs=true")
    result = eol.join(lines)
    if trailing:
        result += eol
    return result


def forward_slash_path(path: Path) -> str:
    return str(Path(os.path.abspath(str(path)))).replace("\\", "/")


# ---------------------------------------------------------------------------
# arcgl.cfg model and variant definitions
# ---------------------------------------------------------------------------


def parse_bool_flag(raw: str) -> bool:
    return str(raw).strip().lower() in ("1", "true", "on", "yes")


def build_arcgl_cfg(variant: str, *, d_flag: Mapping[str, str] | None = None, c_workaround: str = "auto") -> dict[str, str] | None:
    """Return a complete arcgl.cfg key/value mapping for B/C/D, None for A."""
    if variant == "A":
        return None
    base = {key: "0" for key in CFG_KEYS}
    base.update(
        {
            "safe_mode": "0",
            "profiling": "0",
            "state_cache": "0",
            "framebuffer_clear_workaround": "off",
            "indirect_draw_workaround": "0",
            "shader_cache": "0",
            "experimental": "0",
            "profile": "auto",
            "log_file": "arcgl.log",
            "stats_file": "arcgl_stats.json",
        }
    )
    if variant == "B":
        base["safe_mode"] = "1"
        base["framebuffer_clear_workaround"] = "off"
        return base
    if variant == "C":
        if c_workaround not in ("auto", "on"):
            raise UsageError("C workaround mode must be 'auto' or 'on'")
        base["safe_mode"] = "0"
        base["framebuffer_clear_workaround"] = c_workaround
        return base
    if variant == "D":
        if not d_flag:
            raise UsageError("variant D requires a configured experimental performance flag (--d-flag)")
        cfg_c = build_arcgl_cfg("C", c_workaround=c_workaround)
        assert cfg_c is not None
        key = str(d_flag.get("key"))
        value = str(d_flag.get("value"))
        if key == "raster_election":
            return cfg_c
        if key not in EXPERIMENTAL_FLAG_KEYS:
            raise UsageError(f"variant D flag key {key!r} is not one of {', '.join(EXPERIMENTAL_FLAG_KEYS)}")
        if not parse_bool_flag(value):
            raise UsageError(f"variant D flag {key!r} must enable exactly one truthy flag, got {value!r}")
        cfg_c[key] = "1"
        enabled = [k for k in EXPERIMENTAL_FLAG_KEYS if parse_bool_flag(cfg_c[k])]
        if enabled != [key]:
            raise UsageError(f"variant D must enable exactly one experimental flag, got {enabled}")
        return cfg_c
    raise UsageError(f"unknown variant: {variant!r}")


def render_arcgl_cfg(cfg: Mapping[str, str]) -> str:
    lines = ["# ArcGL lab configuration (temporary; generated by tools/run_ab_matrix.py and restored after the matrix)"]
    for key in CFG_KEYS:
        lines.append(f"{key}={cfg[key]}")
    return "\r\n".join(lines) + "\r\n"


def parse_arcgl_cfg_text(text: str) -> dict[str, str]:
    out: dict[str, str] = {}
    for line in re.split(r"\r\n|\n|\r", text):
        trimmed = line.strip()
        if not trimmed or trimmed[0] in ("#", ";", "["):
            continue
        if "=" not in trimmed:
            continue
        key, value = trimmed.split("=", 1)
        out[key.strip().lower()] = value.strip()
    return out


def resolve_d_flag(flag_spec: str | None, mapping_file: str | None) -> dict[str, str] | None:
    if flag_spec == "raster_election" and not mapping_file:
        return {"alias": flag_spec, "key": flag_spec, "value": "1",
                "description": "Voxy fragment subgroup election (JVM property)"}
    mappings: dict[str, dict[str, str]] = {k: dict(v) for k, v in D_FLAG_MAP.items()}
    if mapping_file:
        path = Path(mapping_file)
        if not path.is_file():
            raise UsageError(f"--d-flag-map file not found: {path}")
        try:
            raw = json.loads(path.read_text(encoding="utf-8-sig"))
        except Exception as exc:  # noqa: BLE001
            raise UsageError(f"--d-flag-map is not valid JSON: {exc}") from None
        if not isinstance(raw, dict):
            raise UsageError("--d-flag-map must be a JSON object mapping alias -> {key, value, description?}")
        for alias, entry in raw.items():
            if isinstance(entry, str) and "=" in entry:
                key, value = entry.split("=", 1)
                entry = {"key": key.strip(), "value": value.strip()}
            if not isinstance(entry, dict):
                raise UsageError(f"--d-flag-map[{alias!r}] must be an object or 'key=value' string")
            key = str(entry.get("key", "")).strip()
            value = str(entry.get("value", "")).strip()
            if key not in EXPERIMENTAL_FLAG_KEYS:
                raise UsageError(f"--d-flag-map[{alias!r}] key {key!r} must be one of {', '.join(EXPERIMENTAL_FLAG_KEYS)}")
            if not parse_bool_flag(value):
                raise UsageError(f"--d-flag-map[{alias!r}] value {value!r} must be truthy (1/true/on)")
            mappings[str(alias)] = {
                "key": key,
                "value": "1",
                "description": str(entry.get("description", f"custom mapping {alias} -> {key}=1")),
            }
    if flag_spec is None:
        return None
    spec = flag_spec.strip()
    if spec in mappings:
        chosen = mappings[spec]
    elif "=" in spec:
        key, value = spec.split("=", 1)
        key, value = key.strip(), value.strip()
        if key not in EXPERIMENTAL_FLAG_KEYS or not parse_bool_flag(value):
            raise UsageError(f"--d-flag key=value must target one of {', '.join(EXPERIMENTAL_FLAG_KEYS)} with a truthy value")
        chosen = {"key": key, "value": "1", "description": f"custom mapping {key}=1"}
        spec = key
    else:
        raise UsageError(
            f"unknown --d-flag {flag_spec!r}; known: {', '.join(sorted(mappings))}, or use key=value / --d-flag-map"
        )
    return {"alias": spec, "key": chosen["key"], "value": chosen["value"], "description": chosen.get("description", "")}


def build_variant_definitions(
    variants: Sequence[str],
    dll_path: Path,
    *,
    d_flag: Mapping[str, str] | None,
    c_workaround: str,
) -> dict[str, dict[str, Any]]:
    libname = forward_slash_path(dll_path)
    defs: dict[str, dict[str, Any]] = {}
    for variant in variants:
        cfg = build_arcgl_cfg(variant, d_flag=d_flag, c_workaround=c_workaround)
        if variant == "A":
            description = "Native OpenGL provider (no ArcGL libname argument)."
        elif variant == "B":
            description = "ArcGL provider safe/pass-through (safe_mode=1, workaround off, all flags off)."
        elif variant == "C":
            description = f"ArcGL verified correctness workaround ({c_workaround}), experimental flags off."
        else:
            description = f"Variant C plus exactly one experimental flag: {d_flag['key']}=1."
        defs[variant] = {
            "description": description,
            "provider": "arcgl" if variant in PROVIDER_VARIANTS else "native",
            "libname_present": variant in PROVIDER_VARIANTS,
            "jvm_libname_arg": (LIBNAME_PREFIX + libname) if variant in PROVIDER_VARIANTS else None,
            "arcgl_cfg": cfg,
            "raster_election": bool(variant == "D" and d_flag and d_flag["key"] == "raster_election"),
            "experimental_perf_flag": dict(d_flag) if (variant == "D" and d_flag) else None,
        }
    return defs


# ---------------------------------------------------------------------------
# Schedule
# ---------------------------------------------------------------------------


def build_schedule(seed: int, variants: Sequence[str], blocks: int) -> list[dict[str, Any]]:
    """Mirrored randomized blocks: permutation + reversed permutation.

    For two variants a single block is ABBA or BAAB; every block gives each
    variant one launch in the first half and one at the mirrored position in the
    second half, balancing linear drift and order effects.
    """
    if isinstance(blocks, bool) or not isinstance(blocks, int) or blocks < 1:
        raise UsageError("--blocks must be a positive integer")
    variant_list = list(dict.fromkeys(variants))
    if len(variant_list) < 2:
        raise UsageError("at least two distinct variants are required for a paired matrix")
    for v in variant_list:
        if v not in VARIANTS:
            raise UsageError(f"unsupported variant {v!r}; choose from {', '.join(VARIANTS)}")
    rng = random.Random(int(seed))
    launches: list[dict[str, Any]] = []
    idx = 0
    for block in range(1, blocks + 1):
        perm = variant_list[:]
        rng.shuffle(perm)
        first = perm
        second = list(reversed(perm))
        for half, seq in (("first", first), ("second", second)):
            for pos, variant in enumerate(seq):
                idx += 1
                launches.append(
                    {
                        "launch_index": idx,
                        "block": block,
                        "half": half,
                        "position_in_half": pos,
                        "variant": variant,
                        "status": "pending",
                    }
                )
    return launches


def build_schedule_document(seed: int, variants: Sequence[str], blocks: int) -> dict[str, Any]:
    return {
        "schema": SCHEMA_SCHEDULE,
        "tool": {"name": TOOL_NAME, "version": TOOL_VERSION},
        "created_at_utc": utc_now(),
        "seed": int(seed),
        "rng": "Python random.Random(seed); one shuffle per block; block = permutation + reversed permutation",
        "variants": list(variants),
        "blocks": int(blocks),
        "launches": build_schedule(seed, variants, blocks),
    }


# ---------------------------------------------------------------------------
# Argument parsing helpers
# ---------------------------------------------------------------------------


def parse_variants(raw: str) -> list[str]:
    parts = [p.strip().upper() for p in str(raw).split(",") if p.strip()]
    if not parts:
        raise UsageError("--variants must list at least two variants, e.g. A,C or A,B,C")
    if len(set(parts)) != len(parts):
        raise UsageError("--variants must not contain duplicates")
    for p in parts:
        if p not in VARIANTS:
            raise UsageError(f"unknown variant {p!r}; choose from {', '.join(VARIANTS)}")
    if len(parts) < 2:
        raise UsageError("--variants needs at least two distinct variants for balanced pairing")
    return parts


def parse_camera_arg(raw: str | None) -> dict[str, float]:
    if raw is None:
        return dict(DEFAULT_CAMERA)
    text = str(raw).strip()
    try:
        if text.startswith("{"):
            obj = json.loads(text)
            if not isinstance(obj, dict):
                raise ValueError("camera JSON must be an object")
            missing = [k for k in ("x", "y", "z", "yaw", "pitch") if k not in obj]
            if missing:
                raise ValueError(f"camera JSON missing {', '.join(missing)}")
            camera = {k: float(obj[k]) for k in ("x", "y", "z", "yaw", "pitch")}
        else:
            vals = [float(x) for x in text.split(",")]
            if len(vals) != 5:
                raise ValueError("expected x,y,z,yaw,pitch")
            camera = dict(zip(("x", "y", "z", "yaw", "pitch"), vals))
    except Exception as exc:  # noqa: BLE001
        raise UsageError(f"invalid --camera: {exc}") from None
    if not all(math.isfinite(v) for v in camera.values()):
        raise UsageError("--camera values must be finite")
    return camera


def parse_resolution(raw: str) -> tuple[int, int]:
    match = RESOLUTION_RE.match(str(raw).strip())
    if not match:
        raise UsageError(f"--expect-resolution must look like 1280x720, got {raw!r}")
    width, height = int(match.group(1)), int(match.group(2))
    if width < 320 or height < 240:
        raise UsageError("--expect-resolution is too small")
    return width, height


def parse_json_object(raw: str | None, option: str) -> dict[str, Any]:
    if raw is None:
        return {}
    try:
        obj = json.loads(raw)
    except Exception as exc:  # noqa: BLE001
        raise UsageError(f"{option} is not valid JSON: {exc}") from None
    if not isinstance(obj, dict):
        raise UsageError(f"{option} must be a JSON object")
    return obj


def parse_expected_settings(raw: str | None) -> dict[str, Any]:
    expected = dict(DEFAULT_EXPECTED_SETTINGS)
    if raw:
        override = parse_json_object(raw, "--expected-settings")
        expected.update(override)
    return expected


# ---------------------------------------------------------------------------
# Camera/settings/iris/readiness evaluation
# ---------------------------------------------------------------------------


def normalize_yaw_deg(yaw: float) -> float:
    value = (float(yaw) + 180.0) % 360.0 - 180.0
    if value == -180.0:
        return -180.0
    return value


def angle_diff(a: float, b: float) -> float:
    return abs(((float(a) - float(b) + 180.0) % 360.0) - 180.0)


def camera_matches(snapshot: Mapping[str, Any] | None, requested: Mapping[str, float]) -> list[str]:
    problems: list[str] = []
    if not isinstance(snapshot, Mapping) or snapshot.get("available") is not True:
        return ["camera_unavailable"]
    for key in ("x", "y", "z"):
        value = snapshot.get(key)
        if not is_number(value) or abs(float(value) - float(requested[key])) > CAMERA_POS_TOL:
            problems.append(f"camera_{key}_mismatch")
    yaw = snapshot.get("yaw")
    if not is_number(yaw) or angle_diff(float(yaw), float(requested["yaw"])) > CAMERA_ROT_TOL:
        problems.append("camera_yaw_mismatch")
    pitch = snapshot.get("pitch")
    if not is_number(pitch) or abs(float(pitch) - float(requested["pitch"])) > CAMERA_ROT_TOL:
        problems.append("camera_pitch_mismatch")
    return problems


def compare_settings(settings: Mapping[str, Any] | None, expected: Mapping[str, Any]) -> list[str]:
    problems: list[str] = []
    if not isinstance(settings, Mapping):
        return ["settings_missing"]
    for key, want in expected.items():
        if want is None:
            continue
        if key not in settings or settings.get(key) is None:
            problems.append(f"setting_missing:{key}")
            continue
        got = settings.get(key)
        if isinstance(want, bool) or isinstance(got, bool):
            if bool(got) != bool(want):
                problems.append(f"setting_mismatch:{key}")
        elif is_number(want) and is_number(got):
            if abs(float(got) - float(want)) > 1e-6:
                problems.append(f"setting_mismatch:{key}")
        elif str(got).strip().lower() != str(want).strip().lower():
            problems.append(f"setting_mismatch:{key}")
    return problems


def classify_iris(mods: Sequence[Mapping[str, Any]] | None, iris_shader_pack: Any) -> dict[str, Any]:
    iris_mod = None
    for mod in mods or []:
        if isinstance(mod, Mapping) and mod.get("id") == "iris":
            iris_mod = {"id": "iris", "version": mod.get("version")}
            break
    pack = iris_shader_pack
    pack_text = "" if pack is None else str(pack).strip()
    if iris_mod is None:
        return {"state": "absent", "iris_mod": None, "shader_pack": pack}
    if pack_text.lower() in ("", "(off)", "off", "(none)", "none", "disabled", "(disabled)"):
        return {"state": "loaded_shaders_disabled", "iris_mod": iris_mod, "shader_pack": pack}
    return {"state": "named_shader_pack", "iris_mod": iris_mod, "shader_pack": pack, "pack_name": pack_text}


def mods_digest(mods: Sequence[Mapping[str, Any]] | None) -> str:
    canonical = []
    for mod in mods or []:
        if not isinstance(mod, Mapping):
            continue
        canonical.append({"id": mod.get("id"), "version": mod.get("version")})
    canonical.sort(key=lambda item: (str(item.get("id")), str(item.get("version"))))
    return sha256_text(json.dumps(canonical, sort_keys=True, separators=(",", ":"), ensure_ascii=False))


def mod_versions(mods: Sequence[Mapping[str, Any]] | None) -> dict[str, str]:
    wanted = ("arcgl-diagnostics", "fabricloader", "fabric-api", "iris", "minecraft", "sodium", "voxy")
    out: dict[str, str] = {}
    for mod in mods or []:
        if not isinstance(mod, Mapping):
            continue
        mod_id = mod.get("id")
        if mod_id in wanted:
            out[str(mod_id)] = str(mod.get("version"))
    return out


def summarize_result(result: Mapping[str, Any]) -> dict[str, Any]:
    frame_time = result.get("frame_time_ms") if isinstance(result.get("frame_time_ms"), Mapping) else {}
    render_cpu = result.get("render_cpu_ms") if isinstance(result.get("render_cpu_ms"), Mapping) else {}
    gpu = result.get("gpu_time_ms") if isinstance(result.get("gpu_time_ms"), Mapping) else {}
    voxy = result.get("voxy") if isinstance(result.get("voxy"), Mapping) else {}
    geometry = voxy.get("geometry") if isinstance(voxy.get("geometry"), Mapping) else {}
    metrics = {
        "avg_fps": result.get("avg_fps"),
        "median_fps": result.get("median_fps"),
        "low_1pct_fps": result.get("low_1pct_fps"),
        "low_0_1pct_fps": result.get("low_0_1pct_fps"),
        "frame_time_p99_ms": frame_time.get("p99"),
        "frame_time_avg_ms": frame_time.get("avg"),
        "gpu_avg_ms": gpu.get("avg_ms") if gpu.get("available") is True else None,
        "render_cpu_avg_ms": render_cpu.get("avg"),
    }
    return {
        "metrics": metrics,
        "frame_time_ms": dict(frame_time),
        "render_cpu_ms": dict(render_cpu),
        "gpu_time_ms": dict(gpu),
        "frames": result.get("frames"),
        "frames_dropped_buffer_full": result.get("frames_dropped_buffer_full"),
        "measured_elapsed_ms": result.get("measured_elapsed_ms"),
        "ended_naturally": result.get("ended_naturally"),
        "scenario": result.get("scenario"),
        "warmup_ms": result.get("warmup_ms"),
        "requested_duration_ms": result.get("requested_duration_ms"),
        "options": result.get("options"),
        "camera_start": result.get("camera_start"),
        "camera_end": result.get("camera_end"),
        "lod_toggles": result.get("lod_toggles"),
        "voxy": {
            "mod_loaded": voxy.get("mod_loaded"),
            "mod_version": voxy.get("mod_version"),
            "render_system_present": voxy.get("render_system_present"),
            "render_properties": voxy.get("render_properties"),
            "pipeline_class": voxy.get("pipeline_class"),
            "section_renderer_class": voxy.get("section_renderer_class"),
            "geometry_section_count": geometry.get("section_count"),
            "active_lod_distance_sections": voxy.get("active_lod_distance_sections"),
            "config": voxy.get("config"),
        },
    }


def evaluate_run_manifest(
    rm: Mapping[str, Any],
    args: argparse.Namespace,
    launch: Mapping[str, Any],
    variant_def: Mapping[str, Any],
) -> dict[str, Any]:
    """Validate readiness/metadata from a ``arcgl.benchmark.run.v1`` manifest."""
    reasons: list[str] = []
    warnings: list[str] = []
    readiness: dict[str, Any] = {}
    hw = rm.get("hardware") if isinstance(rm.get("hardware"), Mapping) else {}
    win = rm.get("window") if isinstance(rm.get("window"), Mapping) else {}
    settings = rm.get("settings") if isinstance(rm.get("settings"), Mapping) else {}
    rendering = rm.get("rendering_before") if isinstance(rm.get("rendering_before"), Mapping) else {}
    runs = rm.get("runs") if isinstance(rm.get("runs"), list) else []
    if rm.get("schema") != RUNNER_SCHEMA:
        reasons.append("unexpected_result_schema")
    if len(runs) != 1:
        reasons.append(f"expected_single_run_got_{len(runs)}")
    run = runs[0] if runs and isinstance(runs[0], Mapping) else {}
    res = run.get("result") if isinstance(run.get("result"), Mapping) else {}
    if not res:
        reasons.append("missing_run_result")
    if run and run.get("index") != 1:
        reasons.append("run_index_not_1")

    renderer = str(hw.get("gl_renderer") or "")
    vendor = str(hw.get("gl_vendor") or "")
    gl_version = str(hw.get("gl_version") or "")
    low_renderer = renderer.lower()
    if not renderer:
        reasons.append("renderer_missing")
    if any(marker in low_renderer for marker in SOFTWARE_MARKERS):
        reasons.append("software_renderer_rejected")
    if args.expect_renderer and args.expect_renderer.lower() not in low_renderer:
        reasons.append("unexpected_renderer")
    if args.expect_vendor and args.expect_vendor.lower() not in vendor.lower():
        reasons.append("unexpected_vendor")
    if args.expect_driver and args.expect_driver.lower() not in gl_version.lower():
        reasons.append("unexpected_driver")
    readiness["renderer"] = {
        "gl_vendor": vendor,
        "gl_renderer": renderer,
        "gl_version": gl_version,
        "expected_renderer": args.expect_renderer,
        "expected_vendor": args.expect_vendor,
        "expected_driver": args.expect_driver,
        "software_markers": list(SOFTWARE_MARKERS),
    }

    if win.get("glfw_visible") is not False:
        reasons.append("headless_window_visible")
    if win.get("glfw_monitor") not in (0, None):
        reasons.append("headless_window_has_monitor")
    if win.get("glfw_iconified") is True:
        reasons.append("headless_window_iconified")
    if win.get("width") != args.expect_width or win.get("height") != args.expect_height:
        reasons.append("unexpected_resolution")
    readiness["window"] = dict(win)
    readiness["headless_ok"] = not any(r.startswith("headless_window") for r in reasons)

    mods = hw.get("mods") if isinstance(hw.get("mods"), list) else []
    mods_by_id = {str(m.get("id")): m.get("version") for m in mods if isinstance(m, Mapping)}
    if "voxy" not in mods_by_id:
        reasons.append("voxy_mod_absent")
    voxy = res.get("voxy") if isinstance(res.get("voxy"), Mapping) else {}
    if not (voxy.get("mod_loaded") is True and voxy.get("render_system_present") is True):
        reasons.append("voxy_render_system_absent")
    readiness["voxy"] = {
        "mod_present": "voxy" in mods_by_id,
        "mod_version": mods_by_id.get("voxy"),
        "mod_loaded": voxy.get("mod_loaded"),
        "render_system_present": voxy.get("render_system_present"),
        "section_count": (voxy.get("geometry") or {}).get("section_count") if isinstance(voxy.get("geometry"), Mapping) else None,
    }

    camera_start = res.get("camera_start") if isinstance(res.get("camera_start"), Mapping) else {}
    camera_end = res.get("camera_end") if isinstance(res.get("camera_end"), Mapping) else {}
    camera_start_problems = camera_matches(camera_start, args.camera)
    if camera_start_problems:
        reasons.extend(camera_start_problems)
    if args.scenario in STATIC_CAMERA_SCENARIOS:
        camera_end_problems = camera_matches(camera_end, args.camera)
        if camera_end_problems:
            reasons.extend("end_" + p for p in camera_end_problems)
    readiness["camera"] = {
        "requested": dict(args.camera),
        "start": camera_start,
        "end": camera_end,
        "start_problems": camera_start_problems,
        "static_scenario": args.scenario in STATIC_CAMERA_SCENARIOS,
    }

    setting_mismatches = compare_settings(settings, args.expected_settings)
    reasons.extend(setting_mismatches)
    readiness["settings"] = {
        "observed": dict(settings),
        "expected": dict(args.expected_settings),
        "mismatches": setting_mismatches,
    }

    gpu = res.get("gpu_time_ms") if isinstance(res.get("gpu_time_ms"), Mapping) else {}
    gpu_ok = (
        gpu.get("available") is True
        and is_number(gpu.get("samples"))
        and float(gpu.get("samples", 0)) > 0
        and is_number(gpu.get("avg_ms"))
        and float(gpu.get("avg_ms")) > 0
    )
    if not gpu_ok:
        reasons.append("gpu_timer_unavailable")
    readiness["gpu_timer"] = {
        "available": gpu.get("available"),
        "samples": gpu.get("samples"),
        "avg_ms": gpu.get("avg_ms"),
        "reason": gpu.get("reason"),
    }

    if not res:
        pass
    else:
        if res.get("scenario") != args.scenario:
            reasons.append("scenario_mismatch")
        if res.get("warmup_ms") != args.warmup_ms:
            reasons.append("warmup_mismatch")
        if res.get("requested_duration_ms") != args.duration_ms:
            reasons.append("duration_mismatch")
        frames = res.get("frames")
        if not is_number(frames) or int(frames) <= 0:
            reasons.append("no_frames")
        if res.get("ended_naturally") is not True:
            reasons.append("not_ended_naturally")
        if res.get("frames_dropped_buffer_full") != 0:
            reasons.append("frames_dropped_buffer_full")
        avg = res.get("avg_fps")
        if not is_number(avg) or float(avg) <= 0:
            reasons.append("avg_fps_unavailable")
    if run:
        if run.get("scenario") != args.scenario:
            reasons.append("run_scenario_mismatch")
        if run.get("warmup_ms") != args.warmup_ms:
            reasons.append("run_warmup_mismatch")
        if run.get("duration_ms") != args.duration_ms:
            reasons.append("run_duration_mismatch")
        job = run.get("job") if isinstance(run.get("job"), Mapping) else {}
        if job.get("state") != "completed":
            reasons.append("benchmark_not_completed")
        if res and run.get("benchmark_id") and res.get("benchmark_id") and res.get("benchmark_id") != run.get("benchmark_id"):
            reasons.append("benchmark_id_mismatch")
    metrics_after = run.get("metrics_after") if isinstance(run.get("metrics_after"), Mapping) else {}
    loaded_chunks = metrics_after.get("loaded_chunks")
    if not is_number(loaded_chunks) or float(loaded_chunks) <= 0:
        reasons.append("world_not_loaded")
    readiness["world"] = {
        "world": args.world,
        "loaded_chunks": loaded_chunks,
        "ready_evidence": bool(camera_start.get("available") is True and voxy.get("render_system_present") is True and is_number(loaded_chunks) and float(loaded_chunks) > 0),
    }

    iris = classify_iris(mods, rendering.get("iris_shader_pack"))
    if args.expect_iris_state and iris["state"] != args.expect_iris_state:
        reasons.append("unexpected_iris_state")
    readiness["iris"] = iris

    # Variant configuration consistency: applied record must match the plan.
    variant_applied = run.get("_variant_applied")  # injected by caller via attempt; validated separately in analysis
    del variant_applied

    runtime_hardware = {
        "gl_vendor": vendor,
        "gl_renderer": renderer,
        "gl_version": gl_version,
        "extension_count": hw.get("extension_count"),
        "mods_digest": mods_digest(mods),
        "mod_versions": mod_versions(mods),
    }
    summary = summarize_result(res) if res else summarize_result({})
    summary.update(
        {
            "settings": dict(settings),
            "window": dict(win),
            "iris": iris,
            "hardware": runtime_hardware,
            "voxy": summary.get("voxy") or {},
            "job_state": (run.get("job") or {}).get("state") if isinstance(run.get("job"), Mapping) else None,
            "benchmark_id": run.get("benchmark_id"),
            "errors_snapshot": run.get("errors_snapshot"),
        }
    )
    runtime_full = {
        "hardware": {
            "gl_vendor": vendor,
            "gl_renderer": renderer,
            "gl_version": gl_version,
            "extension_count": hw.get("extension_count"),
            "mods": [{"id": m.get("id"), "version": m.get("version")} for m in mods if isinstance(m, Mapping)],
        },
        "window": dict(win),
        "settings": dict(settings),
        "iris": iris,
        "rendering_before": dict(rendering),
    }
    return {
        "reasons": sorted(set(reasons)),
        "warnings": warnings,
        "readiness": readiness,
        "summary": summary,
        "runtime": runtime_full,
        "variant_applied_expected": {
            "libname_present": bool(variant_def.get("libname_present")),
            "arcgl_cfg": variant_def.get("arcgl_cfg"),
        },
    }


# ---------------------------------------------------------------------------
# Lab backup/apply/restore and session cleanup
# ---------------------------------------------------------------------------


def backup_lab_files(instance_cfg: Path, arcgl_cfg: Path, backup_dir: Path) -> dict[str, Any]:
    backup_dir.mkdir(parents=True, exist_ok=True)
    inst_bytes = instance_cfg.read_bytes()
    inst_backup = backup_dir / "instance.cfg.orig"
    inst_backup.write_bytes(inst_bytes)
    info: dict[str, Any] = {
        "instance_cfg": {
            "path": str(instance_cfg),
            "backup_path": str(inst_backup),
            "sha256": sha256_bytes(inst_bytes),
            "bytes": len(inst_bytes),
            "original_jvm_args": get_instance_cfg_jvm_args(inst_bytes.decode("utf-8-sig")),
        },
        "arcgl_cfg": {
            "path": str(arcgl_cfg),
            "existed": arcgl_cfg.is_file(),
        },
    }
    if arcgl_cfg.is_file():
        cfg_bytes = arcgl_cfg.read_bytes()
        cfg_backup = backup_dir / "arcgl.cfg.orig"
        cfg_backup.write_bytes(cfg_bytes)
        info["arcgl_cfg"].update(
            {
                "backup_path": str(cfg_backup),
                "sha256": sha256_bytes(cfg_bytes),
                "bytes": len(cfg_bytes),
            }
        )
    return info


def apply_lab_variant(
    instance_cfg: Path,
    arcgl_cfg: Path,
    variant: str,
    variant_def: Mapping[str, Any],
) -> dict[str, Any]:
    original_text = instance_cfg.read_bytes().decode("utf-8-sig")
    libname = variant_def.get("jvm_libname_arg")
    provider = variant in PROVIDER_VARIANTS
    new_text = update_instance_cfg_text(original_text, libname if provider else None, set_override_java_args=provider, transitioning=True,
                                        raster_election=bool(variant_def.get("raster_election")))
    instance_cfg.write_bytes(new_text.encode("utf-8"))
    cfg_text = None
    cfg_dict = variant_def.get("arcgl_cfg")
    if cfg_dict is not None:
        cfg_text = render_arcgl_cfg(cfg_dict)
        arcgl_cfg.write_bytes(cfg_text.encode("utf-8"))
    written_tokens = split_command_line_tokens(get_instance_cfg_jvm_args(new_text))
    applied = {
        "variant": variant,
        "libname_present": any(tok.startswith(LIBNAME_PREFIX) for tok in written_tokens),
        "jvm_args_tokens": written_tokens,
        "arcgl_cfg": dict(cfg_dict) if cfg_dict is not None else None,
        "instance_cfg_sha256": sha256_bytes(new_text.encode("utf-8")),
        "arcgl_cfg_sha256": sha256_text(cfg_text) if cfg_text is not None else None,
    }
    return applied


def restore_lab_files(instance_cfg: Path, arcgl_cfg: Path, backup_info: Mapping[str, Any]) -> dict[str, Any]:
    errors: list[str] = []
    info: dict[str, Any] = {"ok": True, "errors": errors, "restored_at_utc": utc_now()}
    inst = backup_info["instance_cfg"]
    try:
        original = Path(inst["backup_path"]).read_bytes()
        instance_cfg.write_bytes(original)
        restored_sha = sha256_file(instance_cfg)
        info["instance_cfg_restored_sha256"] = restored_sha
        info["instance_cfg_matches_original"] = restored_sha == inst["sha256"]
        if restored_sha != inst["sha256"]:
            errors.append("instance.cfg restore hash mismatch")
    except Exception as exc:  # noqa: BLE001
        errors.append(f"instance.cfg restore failed: {exc}")
    cfg_info = backup_info["arcgl_cfg"]
    try:
        if cfg_info.get("existed"):
            original = Path(cfg_info["backup_path"]).read_bytes()
            arcgl_cfg.write_bytes(original)
            restored_sha = sha256_file(arcgl_cfg)
            info["arcgl_cfg_restored_sha256"] = restored_sha
            info["arcgl_cfg_existed"] = True
            info["arcgl_cfg_matches_original"] = restored_sha == cfg_info["sha256"]
            if restored_sha != cfg_info["sha256"]:
                errors.append("arcgl.cfg restore hash mismatch")
        else:
            if arcgl_cfg.exists():
                arcgl_cfg.unlink()
            info["arcgl_cfg_existed"] = False
            info["arcgl_cfg_matches_original"] = not arcgl_cfg.exists()
            if arcgl_cfg.exists():
                errors.append("arcgl.cfg removal failed")
    except Exception as exc:  # noqa: BLE001
        errors.append(f"arcgl.cfg restore failed: {exc}")
    info["ok"] = not errors
    return info


def preflight_session(session_path: Path) -> dict[str, Any]:
    info: dict[str, Any] = {"path": str(session_path), "present_before": False, "stale_removed": False, "active_session_refused": False}
    if not session_path.exists():
        return info
    info["present_before"] = True
    pid = 0
    try:
        data = json.loads(session_path.read_text(encoding="utf-8"))
        if isinstance(data, dict):
            pid = int(data.get("pid") or 0)
    except Exception:  # noqa: BLE001
        pid = 0
    if pid > 0 and pid_alive(pid):
        info["active_session_refused"] = True
        raise UsageError(
            f"an ArcGL Diagnostics session is already active (pid {pid}); close the running game before launching a matrix"
        )
    try:
        session_path.unlink()
        info["stale_removed"] = True
    except OSError as exc:
        raise UsageError(f"cannot remove stale session file {session_path}: {exc}") from None
    return info


def cleanup_owned_session(session_path: Path, pid_hint: int | None, timeout: float) -> dict[str, Any]:
    info: dict[str, Any] = {
        "session_file_absent": False,
        "pid": None,
        "pid_alive_after": None,
        "orphan_killed": False,
        "stale_file_removed": False,
        "actions": [],
        "clean": False,
    }
    pid: int | None = None
    if session_path.exists():
        try:
            data = json.loads(session_path.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                value = int(data.get("pid") or 0)
                if value > 0:
                    pid = value
        except Exception:  # noqa: BLE001
            pid = None
    if pid is None and pid_hint:
        pid = int(pid_hint)
    info["pid"] = pid
    grace_end = time.time() + min(5.0, max(0.5, timeout))
    while time.time() < grace_end:
        file_present = session_path.exists()
        alive = pid_alive(pid) if pid else False
        if not file_present and not alive:
            break
        time.sleep(0.25)
    if session_path.exists():
        try:
            data = json.loads(session_path.read_text(encoding="utf-8"))
            if isinstance(data, dict):
                value = int(data.get("pid") or 0)
                if value > 0:
                    pid = value
                    info["pid"] = pid
        except Exception:  # noqa: BLE001
            pass
    alive = pid_alive(pid) if pid else False
    if alive:
        killed = kill_pid_tree(int(pid))
        info["orphan_killed"] = True
        info["actions"].append(f"killed orphaned game pid {pid} (ok={killed})")
        kill_deadline = time.time() + min(15.0, max(2.0, timeout))
        while time.time() < kill_deadline and pid_alive(int(pid)):
            time.sleep(0.25)
        alive = pid_alive(int(pid))
    if session_path.exists():
        try:
            session_path.unlink()
            info["stale_file_removed"] = True
            info["actions"].append("removed stale session file")
        except OSError as exc:
            info["actions"].append(f"failed to remove session file: {exc.strerror or exc}")
    info["session_file_absent"] = not session_path.exists()
    info["pid_alive_after"] = bool(alive)
    info["clean"] = bool(
        info["session_file_absent"]
        and not info["pid_alive_after"]
        and not info["orphan_killed"]
        and not info["stale_file_removed"]
    )
    return info


# ---------------------------------------------------------------------------
# Runner invocation
# ---------------------------------------------------------------------------


def invoke_runner(
    args: argparse.Namespace,
    launch: Mapping[str, Any],
    run_tag: str,
    raw_root: Path,
    *,
    script_timeout: float,
) -> dict[str, Any]:
    cmd = [
        sys.executable,
        str(TOOLS / "run_benchmark.py"),
        "--tag",
        run_tag,
        "--scenario",
        args.scenario,
        "--warmup-ms",
        str(args.warmup_ms),
        "--duration-ms",
        str(args.duration_ms),
        "--runs",
        "1",
        "--settle-seconds",
        str(args.settle_seconds),
        "--options",
        json.dumps(args.options, separators=(",", ":")),
        "--world",
        args.world,
        "--camera",
        json.dumps(args.camera, separators=(",", ":")),
        "--instance-dir",
        str(args.instance_dir_resolved),
        "--prism-exe",
        str(args.prism_exe_resolved),
        "--expect-renderer",
        args.expect_renderer,
        "--timeout",
        str(args.launch_timeout),
        "--out-dir",
        str(raw_root),
        "--launch",
        "--quit",
        "--no-capture",
        "--runtime-identity",
    ]
    if args.world_state is not None:
        cmd.extend(["--world-state", json.dumps(args.world_state, separators=(",", ":"))])
    raw_root.mkdir(parents=True, exist_ok=True)
    started = time.time()
    timed_out = False
    stdout = ""
    stderr = ""
    exit_code: int | None = None
    popen_kwargs = hidden_subprocess_kwargs()
    proc = subprocess.Popen(
        cmd,
        cwd=str(ROOT),
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        encoding="utf-8",
        errors="replace",
        **popen_kwargs,
    )
    try:
        stdout, stderr = proc.communicate(timeout=script_timeout)
        exit_code = proc.returncode
    except subprocess.TimeoutExpired:
        timed_out = True
        kill_pid_tree(proc.pid)
        try:
            stdout, stderr = proc.communicate(timeout=15)
        except Exception:  # noqa: BLE001
            try:
                proc.kill()
            except Exception:  # noqa: BLE001
                pass
        exit_code = None
    wall = time.time() - started

    saved_path: str | None = None
    failure_path: str | None = None
    for line in stdout.splitlines():
        stripped = line.strip()
        if stripped.startswith("saved: "):
            saved_path = stripped[len("saved: ") :].strip()
        elif stripped.startswith("failure recorded: "):
            failure_path = stripped[len("failure recorded: ") :].strip()
    if not saved_path and not timed_out and exit_code == 0:
        candidates = sorted(raw_root.glob(f"*-{run_tag}/result.json"), key=lambda p: p.stat().st_mtime, reverse=True)
        if candidates:
            saved_path = str(candidates[0])
    return {
        "command": cmd,
        "exit_code": exit_code,
        "timed_out": timed_out,
        "wall_seconds": round(wall, 3),
        "stdout_tail": stdout[-4000:],
        "stderr_tail": stderr[-4000:],
        "saved_path": saved_path,
        "failure_path": failure_path,
        "run_tag": run_tag,
    }


def default_run_timeout(args: argparse.Namespace) -> float:
    # 120s session wait (runner) + world readiness timeout + settle + benchmark
    # window + finalize/quit overhead. Overridable with --run-timeout.
    return float(120.0 + args.launch_timeout + args.settle_seconds + (args.warmup_ms + args.duration_ms) / 1000.0 + 120.0)


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def build_parser() -> argparse.ArgumentParser:
    epilog = """\
variants:
  A  native OpenGL provider (no ArcGL libname JvmArg)
  B  ArcGL provider safe/pass-through (safe_mode=1, workaround off, all flags 0)
  C  ArcGL verified correctness workaround (framebuffer_clear_workaround auto|on),
     experimental flags off
  D  C + exactly one experimental performance flag (see --d-flag / --d-flag-map)

schedule:
  Mirrored randomized blocks persisted with their seed before the first launch:
  each block runs a shuffled permutation of the selected variants followed by its
  reverse (ABBA/BAAB for two variants). Each measured condition is a separate
  JVM launch with --runs 1. All attempts, invalid/excluded runs and reasons are
  recorded in manifest.json.

lab switching and rollback:
  Only the isolated 'instances/ArcGL Lab' instance.cfg JvmArgs and the complete
  arcgl.cfg next to --dll are edited for the duration of the matrix. Original
  bytes are backed up under <out>/<matrix>/backups/ and restored in finally.
  Original instances are never modified. Session tokens are never stored.

readiness checks per launch:
  hidden GLFW window, expected B580/hardware renderer (no software renderer),
  Voxy mod loaded with render system present, world loaded, camera match
  (start and, for static scenarios, end), expected settings/resolution,
  GPU timer queries available and samples > 0, natural end with frames > 0.

exit codes:
  0 all launches valid and restore ok; 2 completed with exclusions/failures;
  3 fatal error/zero valid launches/restore failure; 4 invalid arguments or
  unsafe local config; 130 interrupted.

examples:
  python tools/run_ab_matrix.py --dry-run --tag dry --variants A,C --dll build/Release/arcgl_gl.dll
  python tools/run_ab_matrix.py --tag ac_pairs --variants A,C --blocks 3 --dll build/Release/arcgl_gl.dll
  python tools/run_ab_matrix.py --tag acd_state --variants A,C,D --d-flag state_cache --dll build/Release/arcgl_gl.dll
"""
    parser = _ArgumentParser(
        prog="run_ab_matrix.py",
        description="Controlled paired headless A/B matrix runner (Prism ArcGL Lab + ArcGL Diagnostics).",
        epilog=epilog,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--tag", default="ab_matrix", help="matrix tag used in output directory/run tags (default: ab_matrix)")
    parser.add_argument("--variants", default="A,C", help="comma-separated variants (default: A,C; max 4 unique, at least 2)")
    parser.add_argument("--blocks", type=int, default=DEFAULT_BLOCKS, help=f"mirrored randomized blocks (default {DEFAULT_BLOCKS}; each block = 2 launches per variant)")
    parser.add_argument("--seed", type=int, default=None, help="schedule RNG seed (default: generated and persisted before running)")
    parser.add_argument("--d-flag", default=None, help="variant D experimental flag alias or key=value (built-ins: raster_election, indirect_draw_workaround, state_cache, shader_cache, experimental)")
    parser.add_argument("--d-flag-map", default=None, metavar="JSON", help="optional JSON mapping file alias -> {key, value} for --d-flag")
    parser.add_argument("--c-workaround", choices=("auto", "on"), default="auto", help="variant C framebuffer_clear_workaround mode (default: auto)")
    parser.add_argument("--dll", default=None, metavar="PATH", help="absolute/relative path to ArcGL proxy DLL (required; arcgl.cfg is written next to it for B/C/D)")
    parser.add_argument("--arcgl-cfg", default=None, metavar="PATH", help="optional explicit path to arcgl.cfg; must resolve to <dir of --dll>/arcgl.cfg (the location the proxy loads)")
    parser.add_argument("--prism-exe", default=None, metavar="PATH", help="Prism Launcher executable (default: discovered local install)")
    parser.add_argument("--instance-dir", default=None, metavar="DIR", help=f"isolated lab instance dir (default: %%APPDATA%%/PrismLauncher/instances/{LAB_INSTANCE_NAME})")
    parser.add_argument("--session", default=None, metavar="PATH", help="optional explicit lab diagnostics session file; must resolve to <instance>/minecraft/arcgl-diagnostics-session.json")
    parser.add_argument("--mod-jar", default=None, metavar="PATH", help="optional expected diagnostics mod jar (hash-checked against deployed lab jar; not deployed)")
    parser.add_argument("--scenario", default="static_terrain", help="benchmark scenario name (default: static_terrain)")
    parser.add_argument("--options", default="{}", help="JSON object passed to POST /benchmark/start options")
    parser.add_argument("--world", default=rb.DEFAULT_WORLD, help=f"isolated single-player save name (default: {rb.DEFAULT_WORLD})")
    parser.add_argument("--world-state", default=None, help='optional JSON e.g. {"time_of_day":"6000","weather":"clear"}')
    parser.add_argument("--camera", default=None, help="camera JSON or x,y,z,yaw,pitch (default deterministic scene: -2.4,110.0,244.9,180.0,15.0)")
    parser.add_argument("--warmup-ms", type=int, default=DEFAULT_WARMUP_MS, help=f"warmup per launch in ms (default {DEFAULT_WARMUP_MS})")
    parser.add_argument("--duration-ms", type=int, default=DEFAULT_DURATION_MS, help=f"measurement window per launch in ms (default {DEFAULT_DURATION_MS}; protocol requires >= {MIN_PROTOCOL_DURATION_MS} unless --allow-short-duration)")
    parser.add_argument("--allow-short-duration", action="store_true", help="allow --duration-ms below 30000 for smoke tests (recorded in manifest; not protocol-valid)")
    parser.add_argument("--settle-seconds", type=float, default=DEFAULT_SETTLE_SECONDS, help=f"Voxy settle window before measurement (default {DEFAULT_SETTLE_SECONDS:g})")
    parser.add_argument("--launch-timeout", type=float, default=DEFAULT_LAUNCH_TIMEOUT_S, help=f"world readiness timeout passed to run_benchmark.py (default {DEFAULT_LAUNCH_TIMEOUT_S:g}s)")
    parser.add_argument("--run-timeout", type=float, default=None, help="wall-clock timeout per runner subprocess in seconds (default: computed from launch/readiness/settle/measure window)")
    parser.add_argument("--cleanup-timeout", type=float, default=DEFAULT_CLEANUP_TIMEOUT_S, help=f"session/orphan cleanup timeout per launch (default {DEFAULT_CLEANUP_TIMEOUT_S:g}s)")
    parser.add_argument("--max-consecutive-failures", type=int, default=DEFAULT_MAX_CONSECUTIVE_FAILURES, help=f"stop matrix after this many consecutive failed/excluded launches (default {DEFAULT_MAX_CONSECUTIVE_FAILURES})")
    parser.add_argument("--expect-renderer", default="Intel(R) Arc(TM) B580 Graphics", help="required GL_RENDERER substring (software renderers always rejected)")
    parser.add_argument("--expect-vendor", default="Intel", help="required GL_VENDOR substring (default Intel)")
    parser.add_argument("--expect-driver", default=None, help="optional GL_VERSION substring to enforce, e.g. 32.0.101.8991")
    parser.add_argument("--expect-resolution", default=DEFAULT_EXPECTED_RESOLUTION, help=f"expected hidden window WxH (default {DEFAULT_EXPECTED_RESOLUTION})")
    parser.add_argument("--expected-settings", default=None, metavar="JSON", help="JSON overrides merged over expected anti-throttle settings (render distance 8, simulation 8, cap 260, vsync false, fullscreen false)")
    parser.add_argument("--expect-iris-state", choices=("absent", "loaded_shaders_disabled", "named_shader_pack"), default=None, help="optional required Iris state (always recorded in manifest)")
    parser.add_argument("--out-dir", default=str(ROOT / "reports" / "local" / "ab_matrices"), help="output root directory (default reports/local/ab_matrices; git-ignored)")
    parser.add_argument("--dry-run", action="store_true", help="validate inputs, persist schedule/manifest and print planned lab changes without editing lab files or launching Minecraft")
    return parser


def validate_args(args: argparse.Namespace) -> None:
    if not TAG_RE.match(args.tag or ""):
        raise UsageError("--tag must match [A-Za-z0-9_.-]{1,32}")
    args.variants = parse_variants(args.variants)
    if args.blocks < 1 or args.blocks > 50:
        raise UsageError("--blocks must be in 1..50")
    if args.seed is not None and args.seed < 0:
        raise UsageError("--seed must be a non-negative integer")
    if args.seed is None:
        args.seed = random.SystemRandom().randrange(0, 2**32)
    if args.warmup_ms < 0 or args.warmup_ms > 600000:
        raise UsageError("--warmup-ms must be in 0..600000")
    if args.duration_ms <= 0 or args.duration_ms > MAX_API_DURATION_MS:
        raise UsageError(f"--duration-ms must be in 1..{MAX_API_DURATION_MS}")
    if args.duration_ms < MIN_PROTOCOL_DURATION_MS and not args.allow_short_duration:
        raise UsageError(
            f"--duration-ms must be >= {MIN_PROTOCOL_DURATION_MS} for protocol-valid 30-60s windows "
            "(or pass --allow-short-duration for non-protocol smoke runs)"
        )
    if not math.isfinite(args.settle_seconds) or args.settle_seconds < 0 or args.settle_seconds > 600:
        raise UsageError("--settle-seconds must be in 0..600")
    if not math.isfinite(args.launch_timeout) or args.launch_timeout <= 0 or args.launch_timeout > 3600:
        raise UsageError("--launch-timeout must be in (0, 3600]")
    if args.run_timeout is not None and (not math.isfinite(args.run_timeout) or args.run_timeout <= 0):
        raise UsageError("--run-timeout must be a positive finite number")
    if not math.isfinite(args.cleanup_timeout) or args.cleanup_timeout <= 0 or args.cleanup_timeout > 600:
        raise UsageError("--cleanup-timeout must be in (0, 600]")
    if args.max_consecutive_failures < 1:
        raise UsageError("--max-consecutive-failures must be >= 1")
    args.options = parse_json_object(args.options, "--options")
    args.world_state = parse_json_object(args.world_state, "--world-state") if args.world_state is not None else None
    if args.world_state is not None:
        unknown = set(args.world_state) - {"time_of_day", "weather"}
        if unknown:
            raise UsageError(f"--world-state has unsupported keys: {', '.join(sorted(unknown))}")
    args.camera = parse_camera_arg(args.camera)
    args.expect_width, args.expect_height = parse_resolution(args.expect_resolution)
    args.expected_settings = parse_expected_settings(args.expected_settings)
    if not args.scenario or not re.match(r"^[a-z0-9_]{1,40}$", args.scenario):
        raise UsageError("--scenario must match [a-z0-9_]{1,40}")
    if args.expect_iris_state not in (None, "absent", "loaded_shaders_disabled", "named_shader_pack"):
        raise UsageError("invalid --expect-iris-state")
    if args.d_flag is not None and args.d_flag_map is None:
        resolve_d_flag(args.d_flag, None)  # validate early even when D is not selected
    args.d_flag_resolved = resolve_d_flag(args.d_flag, args.d_flag_map)
    if "D" in args.variants and args.d_flag_resolved is None:
        raise UsageError("variant D requires --d-flag (or --d-flag-map) selecting exactly one experimental performance flag")
    if args.d_flag_map is not None and args.d_flag is None:
        raise UsageError("--d-flag-map requires --d-flag naming the alias to use for variant D")
    if args.d_flag_resolved is not None and "D" not in args.variants:
        raise UsageError("--d-flag was provided but variant D is not in --variants")
    if not args.dll:
        raise UsageError("--dll is required (path to the ArcGL proxy DLL)")
    dll_path = Path(args.dll)
    if not dll_path.is_absolute():
        dll_path = (ROOT / dll_path) if not dll_path.exists() else dll_path
    dll_path = Path(os.path.abspath(str(dll_path)))
    if not dll_path.is_file():
        raise UsageError(f"ArcGL DLL not found: {dll_path}")
    if dll_path.suffix.lower() != ".dll":
        raise UsageError(f"--dll must point to a .dll file: {dll_path}")
    args.dll_resolved = dll_path
    derived_cfg_path = dll_path.parent / "arcgl.cfg"
    if args.arcgl_cfg:
        explicit_cfg = Path(args.arcgl_cfg)
        if not explicit_cfg.is_absolute():
            explicit_cfg = Path(os.path.abspath(str(explicit_cfg)))
        if os.path.normcase(str(explicit_cfg.resolve(strict=False))) != os.path.normcase(str(derived_cfg_path.resolve(strict=False))):
            raise UsageError(
                f"--arcgl-cfg must resolve to the config next to the selected DLL ({derived_cfg_path}); "
                "the ArcGL proxy loads <moduleDir>\\arcgl.cfg automatically"
            )
    args.arcgl_cfg_path = derived_cfg_path

    instance_dir = Path(args.instance_dir) if args.instance_dir else rb.default_instance_dir()
    args.instance_dir_resolved = assert_lab_instance_dir(Path(instance_dir))
    if not args.instance_dir_resolved.exists():
        raise UsageError(f"lab instance directory not found: {args.instance_dir_resolved}")
    args.instance_cfg_path = args.instance_dir_resolved / "instance.cfg"
    if not args.instance_cfg_path.is_file():
        raise UsageError(f"lab instance.cfg not found: {args.instance_cfg_path}")

    prism_exe = Path(args.prism_exe) if args.prism_exe else default_prism_exe()
    if not prism_exe.is_absolute():
        prism_exe = Path(os.path.abspath(str(prism_exe)))
    if not prism_exe.is_file():
        raise UsageError(f"Prism executable not found: {prism_exe}")
    args.prism_exe_resolved = prism_exe

    default_session_path = args.instance_dir_resolved / "minecraft" / arcgl_diag.SESSION_FILE_NAME
    if args.session:
        explicit_session = Path(args.session)
        if not explicit_session.is_absolute():
            explicit_session = Path(os.path.abspath(str(explicit_session)))
        if os.path.normcase(str(explicit_session.resolve(strict=False))) != os.path.normcase(
            str(default_session_path.resolve(strict=False))
        ):
            raise UsageError(
                f"--session must resolve to the lab diagnostics session file ({default_session_path}); "
                "run_benchmark.py and the mod use <instance>/minecraft/arcgl-diagnostics-session.json"
            )
    args.session_path = default_session_path
    args.out_dir_resolved = Path(os.path.abspath(str(args.out_dir)))

    args.mod_jar_info = None
    if args.mod_jar:
        jar_path = Path(args.mod_jar)
        if not jar_path.is_absolute():
            jar_path = Path(os.path.abspath(str(jar_path)))
        if not jar_path.is_file():
            raise UsageError(f"--mod-jar not found: {jar_path}")
        jar_sha = sha256_file(jar_path)
        mods_dir = args.instance_dir_resolved / "minecraft" / "mods"
        deployed: list[dict[str, Any]] = []
        match: str | None = None
        if mods_dir.is_dir():
            for candidate in sorted(mods_dir.glob("arcgl-diagnostics-*.jar")):
                if re.search(r"-(sources|dev|javadoc)\.jar$", candidate.name):
                    continue
                digest = sha256_file(candidate)
                deployed.append({"name": candidate.name, "sha256": digest, "bytes": candidate.stat().st_size})
                if digest == jar_sha:
                    match = candidate.name
        if not match:
            raise UsageError(
                f"--mod-jar sha256 {jar_sha} does not match any deployed arcgl-diagnostics-*.jar in {mods_dir}; "
                "deploy the intended jar with install-test.ps1 first"
            )
        args.mod_jar_info = {"path": str(jar_path), "name": jar_path.name, "sha256": jar_sha, "matched_deployed": match, "deployed": deployed}

    args.run_timeout_resolved = float(args.run_timeout) if args.run_timeout is not None else default_run_timeout(args)


def summarize_planned_variant(original_text: str, variant_def: Mapping[str, Any]) -> dict[str, Any]:
    variant = variant_def["variant"] if "variant" in variant_def else None
    provider = variant in PROVIDER_VARIANTS if variant else bool(variant_def.get("libname_present"))
    if provider:
        updated = update_instance_cfg_text(original_text, variant_def.get("jvm_libname_arg"), set_override_java_args=True,
                                           raster_election=bool(variant_def.get("raster_election")))
    else:
        updated = update_instance_cfg_text(original_text, None, set_override_java_args=False)
    return {
        "instance_cfg_changed": updated != original_text,
        "jvm_args_after": get_instance_cfg_jvm_args(updated),
        "jvm_args_tokens": split_command_line_tokens(get_instance_cfg_jvm_args(updated)),
        "arcgl_cfg": variant_def.get("arcgl_cfg"),
        "arcgl_cfg_text": render_arcgl_cfg(variant_def["arcgl_cfg"]) if variant_def.get("arcgl_cfg") is not None else None,
    }


def main(argv: Sequence[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):
        reconfigure = getattr(stream, "reconfigure", None)
        if callable(reconfigure):
            try:
                reconfigure(encoding="utf-8", errors="replace")
            except Exception:  # noqa: BLE001
                pass
    parser = build_parser()
    try:
        args = parser.parse_args(argv)
    except SystemExit as exc:
        return int(exc.code) if isinstance(exc.code, int) else EXIT_USAGE
    try:
        validate_args(args)
    except UsageError as exc:
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        return EXIT_USAGE

    try:
        variant_defs = build_variant_definitions(
            args.variants, args.dll_resolved, d_flag=args.d_flag_resolved, c_workaround=args.c_workaround
        )
    except UsageError as exc:
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        return EXIT_USAGE
    for variant, definition in variant_defs.items():
        definition["variant"] = variant

    schedule_doc = build_schedule_document(args.seed, args.variants, args.blocks)
    stamp = dt.datetime.now(dt.timezone.utc).strftime("%Y%m%d-%H%M%S")
    out_root = args.out_dir_resolved
    run_dir = out_root / f"{stamp}-{args.tag}"
    suffix = 2
    while run_dir.exists():
        run_dir = out_root / f"{stamp}-{args.tag}-{suffix}"
        suffix += 1
    matrix_id = run_dir.name
    schedule_path = run_dir / "schedule.json"
    manifest_path = run_dir / "manifest.json"

    original_instance_bytes = args.instance_cfg_path.read_bytes()
    original_instance_text = original_instance_bytes.decode("utf-8-sig")
    planned_variants: dict[str, Any] = {}
    for variant in args.variants:
        definition = variant_defs[variant]
        planned_variants[variant] = {
            "description": definition["description"],
            "provider": definition["provider"],
            "libname_present": definition["libname_present"],
            "jvm_libname_arg": definition["jvm_libname_arg"],
            "arcgl_cfg": definition["arcgl_cfg"],
            "raster_election": definition["raster_election"],
            "experimental_perf_flag": definition["experimental_perf_flag"],
            "planned": summarize_planned_variant(original_instance_text, definition),
        }

    manifest: dict[str, Any] = {
        "schema": SCHEMA_MANIFEST,
        "matrix_id": matrix_id,
        "tool": {"name": TOOL_NAME, "version": TOOL_VERSION},
        "created_at_utc": utc_now(),
        "updated_at_utc": utc_now(),
        "status": "dry_run" if args.dry_run else "prepared",
        "dry_run": bool(args.dry_run),
        "git": rb.git_info(),
        "identity_required": True,
        "warnings": [],
        "config": {
            "tag": args.tag,
            "seed": args.seed,
            "blocks": args.blocks,
            "variants": list(args.variants),
            "c_workaround": args.c_workaround,
            "d_flag": dict(args.d_flag_resolved) if args.d_flag_resolved else None,
            "scenario": args.scenario,
            "options": args.options,
            "world": args.world,
            "world_state": args.world_state,
            "camera": dict(args.camera),
            "warmup_ms": args.warmup_ms,
            "duration_ms": args.duration_ms,
            "allow_short_duration": bool(args.allow_short_duration),
            "settle_seconds": args.settle_seconds,
            "launch_timeout_s": args.launch_timeout,
            "run_timeout_s": args.run_timeout_resolved,
            "cleanup_timeout_s": args.cleanup_timeout,
            "max_consecutive_failures": args.max_consecutive_failures,
            "expected": {
                "renderer": args.expect_renderer,
                "vendor": args.expect_vendor,
                "driver": args.expect_driver,
                "resolution": [args.expect_width, args.expect_height],
                "settings": args.expected_settings,
                "iris_state": args.expect_iris_state,
            },
            "protocol": {
                "runs_per_launch": 1,
                "measurement_window_ms": args.duration_ms,
                "measurement_window_protocol_ok": args.duration_ms >= MIN_PROTOCOL_DURATION_MS,
                "hidden_required": True,
                "capture_disabled": True,
                "raw_per_frame_available": False,
                "raw_per_frame_note": "ArcGL Diagnostics result schema v1 exposes aggregate frame/GPU statistics and sample counts only; full raw runner result.json is retained per launch.",
            },
        },
        "inputs": {
            "dll": {"path": str(args.dll_resolved), "sha256": sha256_file(args.dll_resolved), "bytes": args.dll_resolved.stat().st_size},
            "arcgl_cfg_path": str(args.arcgl_cfg_path),
            "instance_cfg_path": str(args.instance_cfg_path),
            "instance_dir": str(args.instance_dir_resolved),
            "prism_exe": {"path": str(args.prism_exe_resolved), "name": args.prism_exe_resolved.name},
            "session_path": str(args.session_path),
            "mod_jar": args.mod_jar_info,
            "out_dir": str(run_dir),
            "schedule_path": str(schedule_path),
            "manifest_path": str(manifest_path),
            "backup_dir": str(run_dir / "backups"),
            "raw_dir": str(run_dir / "raw"),
        },
        "variants": planned_variants,
        "schedule": {
            "schema": SCHEMA_SCHEDULE,
            "seed": args.seed,
            "blocks": args.blocks,
            "variants": list(args.variants),
            "total_launches": len(schedule_doc["launches"]),
            "launches": schedule_doc["launches"],
            "schedule_path": str(schedule_path),
        },
        "lab": {
            "instance_name": LAB_INSTANCE_NAME,
            "instance_cfg_path": str(args.instance_cfg_path),
            "arcgl_cfg_path": str(args.arcgl_cfg_path),
            "original_instance_cfg_sha256": sha256_bytes(original_instance_bytes),
            "original_instance_cfg_jvm_args": get_instance_cfg_jvm_args(original_instance_text),
            "arcgl_cfg_existed_before": args.arcgl_cfg_path.is_file(),
            "backup": None,
            "restore": None,
        },
        "preflight": {},
        "attempts": [],
        "not_run_launches": [],
        "exclusions": {"count": 0, "by_reason": {}},
        "cleanup": {"runs": [], "final_session_absent": None, "orphan_kills": 0},
        "runtime": None,
        "fatal_error": None,
    }

    exit_code = EXIT_OK
    backup_info: dict[str, Any] | None = None
    fatal_error: str | None = None
    restore_info: dict[str, Any] | None = None
    interrupted = False
    launched_any = False

    try:
        if args.dry_run:
            run_dir.mkdir(parents=True, exist_ok=True)
            write_json_atomic(schedule_path, schedule_doc)
            manifest["status"] = "dry_run"
            manifest["lab"]["dry_run_lab_untouched"] = sha256_bytes(args.instance_cfg_path.read_bytes()) == manifest["lab"]["original_instance_cfg_sha256"]
            write_json_atomic(manifest_path, manifest)
            print(f"ArcGL paired A/B matrix dry-run: {matrix_id}")
            print(f"  schedule: seed={args.seed} blocks={args.blocks} variants={','.join(args.variants)} launches={len(schedule_doc['launches'])}")
            print("  order   : " + " ".join(item["variant"] for item in schedule_doc["launches"]))
            for variant in args.variants:
                pv = planned_variants[variant]
                cfg = pv["arcgl_cfg"]
                cfg_text = ", ".join(f"{k}={v}" for k, v in (cfg or {}).items()) if cfg else "<untouched/not used>"
                print(f"  variant {variant}: libname={'yes' if pv['libname_present'] else 'no'}; jvm_args={pv['planned']['jvm_args_after']}")
                print(f"    arcgl.cfg: {cfg_text}")
                if pv["experimental_perf_flag"]:
                    print(f"    experimental flag: {pv['experimental_perf_flag']['key']}={pv['experimental_perf_flag']['value']} ({pv['experimental_perf_flag']['alias']})")
            print(f"  planned files (not written to lab): {args.instance_cfg_path}; {args.arcgl_cfg_path}")
            print(f"  manifest: {manifest_path}")
            print(f"  schedule: {schedule_path}")
            return EXIT_OK

        # Real run: persist schedule BEFORE touching lab files/launching anything.
        run_dir.mkdir(parents=True, exist_ok=True)
        (run_dir / "raw").mkdir(parents=True, exist_ok=True)
        write_json_atomic(schedule_path, schedule_doc)

        # Preflight session state (refuse active game, clean stale file).
        manifest["preflight"]["session"] = preflight_session(args.session_path)

        # Back up lab files before the first edit.
        backup_info = backup_lab_files(args.instance_cfg_path, args.arcgl_cfg_path, run_dir / "backups")
        manifest["lab"]["backup"] = backup_info
        manifest["lab"]["original_arcgl_cfg_sha256"] = backup_info["arcgl_cfg"].get("sha256")
        write_json_atomic(manifest_path, manifest)

        consecutive_failures = 0
        total_launches = len(schedule_doc["launches"])
        for launch in schedule_doc["launches"]:
            if fatal_error:
                manifest["not_run_launches"].append(
                    {"launch_index": launch["launch_index"], "variant": launch["variant"], "block": launch["block"], "half": launch["half"], "reason": "aborted_after_fatal_error"}
                )
                continue
            variant = launch["variant"]
            definition = variant_defs[variant]
            started_utc = utc_now()
            attempt: dict[str, Any] = {
                "launch_index": launch["launch_index"],
                "attempt": 1,
                "block": launch["block"],
                "half": launch["half"],
                "position_in_half": launch["position_in_half"],
                "variant": variant,
                "started_at_utc": started_utc,
                "valid": False,
                "status": "failed",
                "exclusion_reasons": [],
                "warnings": [],
                "runner": None,
                "readiness": None,
                "raw_result": None,
                "result_summary": None,
                "variant_applied": None,
                "cleanup": None,
            }
            try:
                print(f"[{matrix_id}] launch {launch['launch_index']}/{total_launches} block {launch['block']} {launch['half']} variant {variant}")
                # Ensure no active session before launch.
                if args.session_path.exists():
                    leftover = cleanup_owned_session(args.session_path, None, min(5.0, args.cleanup_timeout))
                    attempt["warnings"].append("pre_launch_leftover_session_cleaned")
                    if not leftover.get("session_file_absent") or leftover.get("pid_alive_after"):
                        raise FatalMatrixError("could not clear session before launch; refusing duplicate game process")
                # Apply variant and verify written files.
                applied = apply_lab_variant(args.instance_cfg_path, args.arcgl_cfg_path, variant, definition)
                attempt["variant_applied"] = applied
                if bool(applied["libname_present"]) != bool(definition["libname_present"]):
                    raise FatalMatrixError(f"variant {variant} libname verification failed")
                if definition.get("arcgl_cfg") is not None:
                    written_cfg = parse_arcgl_cfg_text(args.arcgl_cfg_path.read_bytes().decode("utf-8"))
                    if written_cfg != dict(definition["arcgl_cfg"]):
                        raise FatalMatrixError(f"variant {variant} arcgl.cfg verification failed")
                run_tag = f"{args.tag}_l{launch['launch_index']:02d}_{variant}"
                raw_root = run_dir / "raw"
                launched_any = True
                runner_info = invoke_runner(args, launch, run_tag, raw_root, script_timeout=args.run_timeout_resolved)
                attempt["runner"] = {
                    "exit_code": runner_info["exit_code"],
                    "timed_out": runner_info["timed_out"],
                    "wall_seconds": runner_info["wall_seconds"],
                    "run_tag": runner_info["run_tag"],
                    "saved_path": runner_info["saved_path"],
                    "failure_path": runner_info["failure_path"],
                    "stdout_tail": runner_info["stdout_tail"],
                    "stderr_tail": runner_info["stderr_tail"],
                }
                saved_path = Path(runner_info["saved_path"]) if runner_info["saved_path"] else None
                result_manifest: dict[str, Any] | None = None
                if saved_path and saved_path.is_file():
                    try:
                        loaded = json.loads(saved_path.read_text(encoding="utf-8-sig"))
                        if isinstance(loaded, dict):
                            result_manifest = loaded
                    except Exception as exc:  # noqa: BLE001
                        attempt["warnings"].append(f"result_json_unreadable: {exc}")
                pid_hint = None
                if result_manifest and isinstance(result_manifest.get("session"), Mapping):
                    try:
                        pid_hint = int(result_manifest["session"].get("pid") or 0) or None
                    except Exception:  # noqa: BLE001
                        pid_hint = None
                cleanup = cleanup_owned_session(args.session_path, pid_hint, args.cleanup_timeout)
                attempt["cleanup"] = cleanup
                manifest["cleanup"]["runs"].append({"launch_index": launch["launch_index"], "variant": variant, **cleanup})
                if cleanup.get("orphan_killed"):
                    manifest["cleanup"]["orphan_kills"] = int(manifest["cleanup"].get("orphan_kills") or 0) + 1
                    attempt["exclusion_reasons"].append("orphan_process_killed")
                if cleanup.get("stale_file_removed"):
                    attempt["warnings"].append("stale_session_file_removed_after_runner")
                if cleanup.get("pid_alive_after") or not cleanup.get("session_file_absent"):
                    raise FatalMatrixError("owned game process/session could not be cleaned up; refusing to continue")

                if runner_info["timed_out"]:
                    attempt["exclusion_reasons"].append("runner_timeout")
                if runner_info["exit_code"] != 0:
                    attempt["exclusion_reasons"].append(f"runner_exit_{runner_info['exit_code']}")
                    if runner_info.get("failure_path") and Path(runner_info["failure_path"]).is_file():
                        try:
                            failure = json.loads(Path(runner_info["failure_path"]).read_text(encoding="utf-8-sig"))
                            attempt["runner"]["failure_error"] = failure.get("error")
                        except Exception:  # noqa: BLE001
                            pass
                if result_manifest is None:
                    attempt["exclusion_reasons"].append("result_manifest_missing")
                else:
                    evaluated = evaluate_run_manifest(result_manifest, args, launch, definition)
                    import runtime_identity
                    identity = result_manifest.get("runtime_identity")
                    attempt["runtime_identity"] = identity
                    if not runtime_identity.validate(identity, launch["variant"],
                                                     manifest["inputs"]["dll"]["sha256"],
                                                     attempt["variant_applied"].get("arcgl_cfg_sha256"),
                                                     definition.get("raster_election", False)):
                        attempt["exclusion_reasons"].append("runtime_identity_mismatch")
                    attempt["readiness"] = evaluated["readiness"]
                    attempt["result_summary"] = evaluated["summary"]
                    attempt["exclusion_reasons"].extend(evaluated["reasons"])
                    attempt["warnings"].extend(evaluated["warnings"])
                    if manifest.get("runtime") is None:
                        manifest["runtime"] = evaluated["runtime"]
                    if saved_path is not None:
                        try:
                            rel = saved_path.resolve().relative_to(run_dir.resolve()).as_posix()
                        except ValueError:
                            rel = os.path.relpath(str(saved_path), str(run_dir)).replace("\\", "/")
                        attempt["raw_result"] = {
                            "path": rel,
                            "sha256": sha256_file(saved_path),
                            "bytes": saved_path.stat().st_size,
                            "schema": result_manifest.get("schema"),
                        }
                    # Raw manifest cross-check of variant configuration is done by paired_analysis;
                    # here verify the applied variant matches the plan.
                    attempt["variant_config_ok"] = bool(
                        bool((attempt.get("variant_applied") or {}).get("libname_present")) == bool(definition.get("libname_present"))
                        and ((attempt.get("variant_applied") or {}).get("arcgl_cfg") == definition.get("arcgl_cfg"))
                    )
                    if not attempt["variant_config_ok"]:
                        attempt["exclusion_reasons"].append("variant_config_mismatch")
                # De-duplicate reasons preserving order.
                attempt["exclusion_reasons"] = list(dict.fromkeys(attempt["exclusion_reasons"]))
                attempt["valid"] = not attempt["exclusion_reasons"]
                attempt["status"] = "valid" if attempt["valid"] else ("failed" if (runner_info["timed_out"] or runner_info["exit_code"] != 0 or result_manifest is None) else "excluded")
                attempt["finished_at_utc"] = utc_now()
                if not attempt["valid"]:
                    consecutive_failures += 1
                else:
                    consecutive_failures = 0
                manifest["attempts"].append(attempt)
                manifest["updated_at_utc"] = utc_now()
                manifest["status"] = "running"
                write_json_atomic(manifest_path, manifest)
                print(
                    f"  -> {attempt['status']}"
                    + (f" ({', '.join(attempt['exclusion_reasons'])})" if attempt["exclusion_reasons"] else "")
                    + (
                        f" avg_fps={attempt['result_summary']['metrics'].get('avg_fps'):.2f} frames={attempt['result_summary'].get('frames')}"
                        if attempt.get("result_summary") and is_number((attempt["result_summary"].get("metrics") or {}).get("avg_fps"))
                        else ""
                    )
                )
                if consecutive_failures >= args.max_consecutive_failures:
                    raise FatalMatrixError(
                        f"{consecutive_failures} consecutive failed/excluded launches reached --max-consecutive-failures"
                    )
            except FatalMatrixError as exc:
                fatal_error = str(exc)
                attempt["exclusion_reasons"] = list(dict.fromkeys(list(attempt.get("exclusion_reasons") or []) + ["fatal_error"]))
                attempt["valid"] = False
                attempt["status"] = "failed"
                attempt["finished_at_utc"] = utc_now()
                if attempt not in manifest["attempts"]:
                    manifest["attempts"].append(attempt)
                manifest["fatal_error"] = fatal_error
                manifest["updated_at_utc"] = utc_now()
                write_json_atomic(manifest_path, manifest)
                break
            except KeyboardInterrupt:
                interrupted = True
                raise
    except UsageError as exc:
        # Preflight UsageError can happen before backups/schedule (e.g. active session).
        print(f"{TOOL_NAME}: error: {exc}", file=sys.stderr)
        fatal_error = str(exc)
        exit_code = EXIT_USAGE
        manifest["fatal_error"] = fatal_error
        manifest["status"] = "aborted"
    except KeyboardInterrupt:
        interrupted = True
        exit_code = EXIT_INTERRUPTED
        manifest["fatal_error"] = "interrupted"
        manifest["status"] = "interrupted"
    except FatalMatrixError as exc:
        fatal_error = str(exc)
        manifest["fatal_error"] = fatal_error
        manifest["status"] = "aborted"
    except Exception as exc:  # noqa: BLE001
        fatal_error = f"unexpected error: {type(exc).__name__}: {exc}"
        manifest["fatal_error"] = fatal_error
        manifest["status"] = "aborted"
    finally:
        # Restore lab files whenever backups were created (including interrupts/failures).
        if not args.dry_run and backup_info is not None:
            try:
                restore_info = restore_lab_files(args.instance_cfg_path, args.arcgl_cfg_path, backup_info)
            except Exception as exc:  # noqa: BLE001
                restore_info = {"ok": False, "errors": [f"restore exception: {exc}"], "restored_at_utc": utc_now()}
            manifest["lab"]["restore"] = restore_info
            if not restore_info.get("ok"):
                manifest["warnings"].append("lab config restore failed; restore backups manually from " + str(run_dir / "backups"))
                exit_code = EXIT_FATAL
        if not args.dry_run:
            # Best-effort final cleanup if an unexpected exception left a session
            # file behind after at least one owned launch.
            if launched_any and args.session_path.exists():
                final_cleanup = cleanup_owned_session(args.session_path, None, min(10.0, args.cleanup_timeout))
                manifest["cleanup"]["final_cleanup"] = final_cleanup
                manifest["cleanup"]["runs"].append({"launch_index": None, "variant": None, **final_cleanup})
                if final_cleanup.get("orphan_killed"):
                    manifest["cleanup"]["orphan_kills"] = int(manifest["cleanup"].get("orphan_kills") or 0) + 1
            # Final session/idempotence check; never leave a stale file we own.
            final_session_ok = not args.session_path.exists()
            manifest["cleanup"]["final_session_absent"] = final_session_ok
            if not final_session_ok:
                manifest["warnings"].append("session file still present after matrix; last cleanup may have failed")
                exit_code = EXIT_FATAL
            # Mark remaining schedule launches as not_run if aborted early.
            if fatal_error or interrupted:
                attempted_indices = {a["launch_index"] for a in manifest["attempts"]}
                for launch in schedule_doc["launches"]:
                    if launch["launch_index"] not in attempted_indices and not any(
                        nr["launch_index"] == launch["launch_index"] for nr in manifest["not_run_launches"]
                    ):
                        manifest["not_run_launches"].append(
                            {
                                "launch_index": launch["launch_index"],
                                "variant": launch["variant"],
                                "block": launch["block"],
                                "half": launch["half"],
                                "reason": "interrupted" if interrupted else "not_run_after_abort",
                            }
                        )
            # Exclusion summary (attempts + not-run scheduled launches).
            by_reason: dict[str, int] = {}
            for att in manifest["attempts"]:
                if att.get("valid"):
                    continue
                for reason in att.get("exclusion_reasons") or ["unknown"]:
                    key = reason.split(":", 1)[0]
                    by_reason[key] = by_reason.get(key, 0) + 1
            for nr in manifest.get("not_run_launches") or []:
                key = f"not_run:{nr.get('reason', 'unknown')}"
                by_reason[key] = by_reason.get(key, 0) + 1
            manifest["exclusions"] = {
                "count": sum(1 for a in manifest["attempts"] if not a.get("valid")) + len(manifest.get("not_run_launches") or []),
                "by_reason": by_reason,
                "excluded_launches": [
                    {"launch_index": a["launch_index"], "variant": a["variant"], "status": a["status"], "reasons": a.get("exclusion_reasons") or []}
                    for a in manifest["attempts"]
                    if not a.get("valid")
                ],
                "not_run_launches": manifest.get("not_run_launches") or [],
            }
            total = len(schedule_doc["launches"])
            valid_count = sum(1 for a in manifest["attempts"] if a.get("valid"))
            if interrupted:
                exit_code = EXIT_INTERRUPTED
                manifest["status"] = "interrupted"
            elif fatal_error:
                if exit_code != EXIT_USAGE:
                    exit_code = EXIT_FATAL
                if manifest["status"] not in ("aborted",):
                    manifest["status"] = "aborted"
            elif valid_count == 0:
                exit_code = EXIT_FATAL
                manifest["status"] = "failed"
            elif valid_count < total or manifest["exclusions"]["count"] > 0:
                exit_code = EXIT_PARTIAL
                manifest["status"] = "incomplete"
            else:
                exit_code = EXIT_OK
                manifest["status"] = "completed"
            manifest["summary"] = {
                "scheduled_launches": total,
                "attempted_launches": len(manifest["attempts"]),
                "valid_launches": valid_count,
                "excluded_launches": sum(1 for a in manifest["attempts"] if not a.get("valid")),
                "not_run_launches": len(manifest["not_run_launches"]),
                "exit_code": exit_code,
            }
        manifest["updated_at_utc"] = utc_now()
        try:
            run_dir.mkdir(parents=True, exist_ok=True)
            write_json_atomic(manifest_path, manifest)
        except Exception as exc:  # noqa: BLE001
            print(f"{TOOL_NAME}: error: failed to write manifest: {exc}", file=sys.stderr)
            exit_code = EXIT_FATAL
    if args.dry_run:
        return exit_code
    print(f"matrix {manifest_id(manifest)}: status={manifest['status']} exit={exit_code} manifest={manifest_path}")
    ex = manifest.get("exclusions") or {}
    if ex.get("count"):
        print(f"excluded/not-run: {ex['count']} ({json.dumps(ex.get('by_reason') or {}, sort_keys=True)})")
    if fatal_error:
        print(f"error: {fatal_error}", file=sys.stderr)
    if restore_info:
        print(f"lab restore: ok={restore_info.get('ok')} instance.cfg={restore_info.get('instance_cfg_matches_original')} arcgl.cfg={restore_info.get('arcgl_cfg_matches_original')}")
    return exit_code


def manifest_id(manifest: Mapping[str, Any]) -> str:
    return str(manifest.get("matrix_id", "unknown"))


if __name__ == "__main__":
    raise SystemExit(main())
