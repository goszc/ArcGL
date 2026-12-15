#!/usr/bin/env python3
"""Generate ArcGL's self-contained local HTML performance dashboard.

Only real data is rendered:
  * sanitized benchmark summary JSON files (schema arcgl.benchmark.summary.v1,
    generic top-level lists of run objects, or single run objects),
  * optional dashboard metadata JSON (schema arcgl.dashboard.meta.v1),
  * optional EXPERIMENTS.md experiment records.

Missing values are rendered as pending/dash; nothing is estimated or invented.
The generated HTML embeds its CSS and JavaScript (no CDNs or external assets).
"""
from __future__ import annotations

import argparse
import copy
import html
import json
import math
import re
import sys
from datetime import datetime, timezone
from pathlib import Path
from typing import Any

REPO_ROOT = Path(__file__).resolve().parent.parent
DEFAULT_INPUT = REPO_ROOT / "reports" / "benchmarks"

SUMMARY_SCHEMA = "arcgl.benchmark.summary.v1"
META_SCHEMA = "arcgl.dashboard.meta.v1"

FPS_KEYS = ("avg", "median", "low_1pct", "low_0_1pct")
FRAMETIME_KEYS = ("p50", "p95", "p99", "p999")
RUN_MARKER_KEYS = {
    "run_id",
    "commit_sha",
    "branch",
    "driver",
    "gpu",
    "benchmark_version",
    "config",
    "settings",
    "fps",
    "frametime_ms",
    "cpu_time_ms",
    "gpu_time_ms",
    "vram_mb",
    "correctness",
    "stability",
    "variance",
    "decision",
    "source_path",
}
META_MARKER_KEYS = {"confirmed_defects", "confirmed_defect", "defects", "hypotheses"}

# ---------------------------------------------------------------------------
# Path sanitization and small formatting helpers
# ---------------------------------------------------------------------------

# Drive-letter paths, but not URL schemes such as https:// (the drive letter is
# rejected when preceded by an alphanumeric / scheme character).
WIN_ABS_RE = re.compile(r"(?<![A-Za-z0-9+.\-])(?:\\\\\?\\)?[A-Za-z]:[\\/][^\s\"'<>|]*")
UNC_RE = re.compile(r"\\\\[^\\\s\"'<>|]+\\[^\s\"'<>|]+")
POSIX_HOME_RE = re.compile(r"(?<![\w.])/(?:home|Users)/[^\s\"'<>|]+")
TRAILING_PUNCT = ".,;:)]}"


def _redact_path_token(token: str) -> str:
    """Turn an absolute path into a repo-relative path or <local>/<basename>."""
    cleaned = token.strip().strip("\"'")
    if cleaned.startswith("\\\\?\\"):
        cleaned = cleaned[4:]
    if cleaned.startswith("\\\\?\\UNC\\"):
        cleaned = "\\\\" + cleaned[8:]
    norm = cleaned.replace("\\", "/")
    root_norm = str(REPO_ROOT).replace("\\", "/").rstrip("/")
    low, low_root = norm.lower(), root_norm.lower()
    if low == low_root:
        return "."
    if low.startswith(low_root + "/"):
        rel = norm[len(root_norm) + 1 :]
        return rel or "."
    base = norm.rstrip("/").split("/")[-1] if norm.rstrip("/") else ""
    return f"<local>/{base}" if base else "<local>"


def _redact_match(match: re.Match[str]) -> str:
    token = match.group(0)
    suffix = ""
    while token and token[-1] in TRAILING_PUNCT:
        suffix = token[-1] + suffix
        token = token[:-1]
    if not token:
        return match.group(0)
    return _redact_path_token(token) + suffix


def sanitize_text(value: Any, *, multiline: bool = False) -> str:
    """Sanitize arbitrary text for display; never returns a user-absolute path."""
    if value is None:
        return ""
    text = value if isinstance(value, str) else str(value)
    text = text.replace("\r\n", "\n").replace("\r", "\n")
    for pattern in (WIN_ABS_RE, UNC_RE, POSIX_HOME_RE):
        text = pattern.sub(_redact_match, text)
    # Drop control characters other than newline/tab.
    text = "".join(ch if ch in "\n\t" or ord(ch) >= 32 else " " for ch in text)
    if multiline:
        text = re.sub(r"[ \t]+\n", "\n", text)
        return text.strip()
    return re.sub(r"\s+", " ", text).strip()


def sanitize_value(value: Any) -> Any:
    if isinstance(value, str):
        return sanitize_text(value)
    if isinstance(value, dict):
        return {sanitize_text(str(k)): sanitize_value(v) for k, v in value.items()}
    if isinstance(value, list):
        return [sanitize_value(v) for v in value]
    if isinstance(value, float) and not math.isfinite(value):
        return None
    return value


def clean_line(value: Any) -> str:
    return sanitize_text(value, multiline=False)


def clean_block(value: Any) -> str:
    return sanitize_text(value, multiline=True)


def esc(value: Any) -> str:
    return html.escape("" if value is None else str(value), quote=True)


def display_path(path: Path) -> str:
    """Return a sanitized repo-relative path for UI/messages."""
    try:
        rel = path.resolve().relative_to(REPO_ROOT.resolve())
        return rel.as_posix()
    except (ValueError, OSError):
        return sanitize_text(str(path))


def as_number(value: Any) -> float | int | None:
    if isinstance(value, bool) or value is None:
        return None
    if isinstance(value, (int, float)):
        if isinstance(value, float) and not math.isfinite(value):
            return None
        return value
    return None


def format_compact(value: Any) -> str:
    if value is None or value == "" or value == {} or value == []:
        return ""
    if isinstance(value, dict):
        parts: list[str] = []
        for key, val in value.items():
            if isinstance(val, (dict, list)):
                val = json.dumps(val, ensure_ascii=False, sort_keys=True)
            parts.append(f"{key}={val}")
        return sanitize_text(", ".join(parts))
    if isinstance(value, list):
        return sanitize_text(", ".join(format_compact(item) for item in value))
    return sanitize_text(str(value))


def truncate(text: str, limit: int) -> str:
    if len(text) <= limit:
        return text
    return text[: max(0, limit - 3)].rstrip() + "..."


def fmt_num(value: float | int | None, digits: int) -> str:
    if value is None:
        return "&mdash;"
    return html.escape(format(value, f".{digits}f"))


def fmt_vram(value: float | int | None) -> str:
    if value is None:
        return "&mdash;"
    if float(value).is_integer():
        return html.escape(f"{value:,.0f}")
    return html.escape(f"{value:,.1f}")


def badge_class(text: str) -> str:
    upper = text.upper()
    if "SYNTHETIC" in upper or "FIXTURE" in upper:
        return "badge-purple"
    if any(tok in upper for tok in ("REVERT", "FAIL", "REJECT", "INVALID")):
        return "badge-red"
    if any(tok in upper for tok in ("KEEP", "CONFIRMED", "PASS", "VERIFIED")):
        return "badge-green"
    if any(
        tok in upper
        for tok in (
            "INVESTIGATE",
            "PENDING",
            "UNVERIFIED",
            "OPEN QUESTION",
            "PARTIAL",
            "DIAGNOSTIC",
            "UNKNOWN",
        )
    ):
        return "badge-amber"
    return "badge-neutral"


def render_badge(value: Any, *, default: str = "PENDING") -> str:
    if value is None or (isinstance(value, str) and not value.strip()):
        text = default
    elif isinstance(value, bool):
        text = "PASS" if value else "FAIL"
    else:
        text = clean_line(value) or default
    return f'<span class="badge {badge_class(text)}">{esc(text)}</span>'


def md_lite(text: str) -> str:
    """Very small, XSS-safe Markdown subset renderer (escape first, then tags)."""
    safe = html.escape(sanitize_text(text, multiline=True), quote=False)
    safe = re.sub(r"\*\*(.+?)\*\*", r"<strong>\1</strong>", safe, flags=re.S)
    safe = re.sub(r"`([^`\n]+)`", r"<code>\1</code>", safe)
    return safe.replace("\n", "<br>")


# ---------------------------------------------------------------------------
# Embedded defaults (clearly marked in the UI as not live benchmark data)
# ---------------------------------------------------------------------------

EMBEDDED_DEFECT_SOURCE = (
    "Embedded defaults built into tools/generate_dashboard.py from EXPERIMENTS.md "
    "EXP-0001, reports/latest-summary.md and reports/research.md (verified 2026-12-15). "
    "Not live benchmark data."
)
EMBEDDED_HYPOTHESIS_SOURCE = (
    "Embedded defaults built into tools/generate_dashboard.py from reports/research.md, "
    "EXPERIMENTS.md and PROJECT_STATE.md. Not live benchmark data."
)

EMBEDDED_DEFECTS: list[dict[str, str]] = [
    {
        "id": "EXP-0001 / Voxy #656",
        "title": "DSA named depth clear silently no-ops on Intel Arc B580 (driver 32.0.101.8991)",
        "status": "CONFIRMED",
        "confidence": (
            "Confirmed for the native DSA depth case on B580 / driver 32.0.101.8991 by an "
            "independent local WGL probe (EXP-0001); upstream Voxy #656 is OPEN with a "
            "matching controlled A/B."
        ),
        "environment": (
            "Intel Arc B580 12 GB, Intel driver 32.0.101.8991, Windows 11 build 26300, "
            "hidden native WGL window, GL 3.3 and 4.6 core, no competing game process."
        ),
        "root_cause": (
            "Observed defect: `glClearNamedFramebufferfv(fbo, GL_DEPTH, 0, {1.0})` returns "
            "`GL_NO_ERROR` and leaves a DSA-created immutable depth texture/FBO unchanged when "
            "`fbo` is not the current draw framebuffer. The exact mechanism inside the Intel "
            "OpenGL ICD is unknown."
        ),
        "evidence": (
            "Pre-filled depth 0.25 stayed 0.25 in all 4096/4096 samples (64x64) and "
            "1,902,720/1,902,720 samples (1920x991); framebuffer reported complete (36053). "
            "Bind + `glClearBufferfv`, named clear while bound, and classic mutable objects "
            "all wrote 1.0. In Voxy, reverse-Z depth bounds stay zero, so distant LOD "
            "fragments are discarded."
        ),
        "workaround": (
            "Narrow ArcGL wrapper enabled only on matching Intel profiles: save "
            "`GL_DRAW_FRAMEBUFFER_BINDING`, bind `GL_DRAW_FRAMEBUFFER` to target, call "
            "`glClearBufferfv(GL_DEPTH, 0, value)`, restore the draw binding unconditionally. "
            "Read binding, scissor, masks and pre-existing GL errors are preserved; "
            "`safe_mode=1` bypasses every wrapper. Proxy self-test: 20/20 PASS on B580 "
            "(diagnostic GCC build); valid in-game terrain A/B pending measurement."
        ),
        "source": "EXPERIMENTS.md EXP-0001; reports/latest-summary.md; reports/research.md; Voxy #656",
    }
]

EMBEDDED_HYPOTHESES: list[dict[str, str]] = [
    {
        "title": "glMultiDrawElementsIndirectCountARB slowdown on Arc B580 (Voxy #333, IGCIT #1350)",
        "status": "UNVERIFIED",
        "detail": (
            "Public reports on driver 32.0.101.8425 describe up to ~30 ms cost in Voxy; "
            "IGCIT #1350 was closed as a support request without a fix, and Spark may "
            "misattribute async GPU work. No local measurement yet; native delayed "
            "timer-query microbenchmarks are pending measurement."
        ),
        "source": "reports/research.md",
    },
    {
        "title": "Scope of the named-clear defect",
        "status": "OPEN QUESTION",
        "detail": (
            "Whether `glClearNamedFramebufferfv` also fails for DSA color/stencil clears, or "
            "only when the target differs from draw FBO 0, is untested. The workaround stays "
            "depth-only until probes justify broadening."
        ),
        "source": "reports/research.md section 5",
    },
    {
        "title": "Per-call overhead of the depth-clear wrapper",
        "status": "PENDING MEASUREMENT",
        "detail": (
            "Cost of `glIsFramebuffer` plus `glGetIntegerv(GL_DRAW_FRAMEBUFFER_BINDING)` per "
            "wrapped clear is not measured. Shadowed binding state would be considered only "
            "if the overhead is material and provably safe across all binding paths."
        ),
        "source": "EXPERIMENTS.md EXP-0001",
    },
    {
        "title": "In-game Voxy 0.2.19-beta distant terrain A/B on driver 8991",
        "status": "PENDING MEASUREMENT",
        "detail": (
            "An identical-camera baseline/candidate screenshot pair is not yet valid: the "
            "earlier candidate screenshot showed the Game Menu and is excluded. Programmatic "
            "capture through ArcGL Diagnostics is required."
        ),
        "source": "PROJECT_STATE.md",
    },
]

# ---------------------------------------------------------------------------
# Input loading
# ---------------------------------------------------------------------------


class InputError(Exception):
    """User-facing input problem with a sanitized message."""


def load_json(path: Path) -> Any:
    try:
        return json.loads(path.read_text(encoding="utf-8-sig"))
    except OSError as exc:
        raise InputError(f"cannot read {display_path(path)}: {exc.strerror or exc}") from exc
    except json.JSONDecodeError as exc:
        raise InputError(
            f"invalid JSON in {display_path(path)} (line {exc.lineno}, column {exc.colno})"
        ) from exc


def normalize_run(item: dict[str, Any], source_label: str) -> dict[str, Any]:
    fps_in = item.get("fps") if isinstance(item.get("fps"), dict) else {}
    ft_in = item.get("frametime_ms") if isinstance(item.get("frametime_ms"), dict) else {}

    run_id = clean_line(item.get("run_id")) or "unknown-run"
    config = clean_line(item.get("config")) or "unconfigured"
    gpu = clean_line(item.get("gpu")) or "pending"
    driver = clean_line(item.get("driver")) or "pending"
    branch = clean_line(item.get("branch")) or "pending"
    decision_raw = item.get("decision")
    decision = clean_line(decision_raw) if not isinstance(decision_raw, bool) else None
    if isinstance(decision_raw, bool):
        decision = "KEEP" if decision_raw else "REVERT"
    source_path = clean_line(item.get("source_path")) or source_label

    settings = sanitize_value(item.get("settings"))
    variance = sanitize_value(item.get("variance"))
    variance_text = format_compact(variance)

    correctness_raw = item.get("correctness")
    stability_raw = item.get("stability")

    run: dict[str, Any] = {
        "run_id": run_id,
        "commit_sha": clean_line(item.get("commit_sha")),
        "branch": branch,
        "driver": driver,
        "gpu": gpu,
        "benchmark_version": clean_line(item.get("benchmark_version")),
        "config": config,
        "settings": settings,
        "settings_text": format_compact(settings),
        "fps": {key: as_number(fps_in.get(key)) for key in FPS_KEYS},
        "frametime_ms": {key: as_number(ft_in.get(key)) for key in FRAMETIME_KEYS},
        "cpu_time_ms": as_number(item.get("cpu_time_ms")),
        "gpu_time_ms": as_number(item.get("gpu_time_ms")),
        "vram_mb": as_number(item.get("vram_mb")),
        "correctness": correctness_raw,
        "stability": stability_raw,
        "variance": variance,
        "variance_text": variance_text,
        "decision": decision,
        "source_path": source_path,
        "notes": clean_block(item.get("notes") or item.get("note") or ""),
        "synthetic": False,
    }
    run["filter_display"] = {
        "gpu": gpu,
        "driver": driver,
        "branch": branch,
        "config": config,
        "decision": decision or "PENDING",
    }
    marker_text = " ".join(
        str(run.get(key) or "") for key in ("run_id", "config", "notes", "branch", "decision")
    ).lower()
    run["synthetic"] = "synthetic" in marker_text or "fixture" in marker_text
    return run


def extract_runs(data: Any) -> list[Any] | None:
    """Return raw run candidates, or None if this is not a summary document."""
    if isinstance(data, list):
        return data
    if not isinstance(data, dict):
        return None
    schema = data.get("schema")
    if schema == SUMMARY_SCHEMA:
        for key in ("runs", "results", "benchmarks"):
            if isinstance(data.get(key), list):
                return data[key]
        if any(key in data for key in RUN_MARKER_KEYS):
            return [data]
        return []
    if schema == META_SCHEMA or any(key in data for key in META_MARKER_KEYS):
        return None
    for key in ("runs", "results", "benchmarks"):
        if isinstance(data.get(key), list) and not any(
            key_name in data for key_name in ("tool", "depthCases")
        ):
            return data[key]
    if any(key in data for key in RUN_MARKER_KEYS):
        return [data]
    return None


def is_metadata_doc(data: Any) -> bool:
    if not isinstance(data, dict):
        return False
    if data.get("schema") == META_SCHEMA:
        return True
    if data.get("schema") == SUMMARY_SCHEMA:
        return False
    return any(key in data for key in META_MARKER_KEYS)


def normalize_defect(item: Any, source_label: str) -> dict[str, str]:
    if isinstance(item, str):
        item = {"title": item}
    if not isinstance(item, dict):
        return {
            "id": "DEFECT",
            "title": clean_line(str(item)),
            "status": "UNVERIFIED",
            "confidence": "",
            "environment": "",
            "root_cause": "",
            "evidence": "",
            "workaround": "",
            "source": source_label,
        }
    source = clean_block(item.get("source")) or source_label
    return {
        "id": clean_line(item.get("id")) or "DEFECT",
        "title": clean_line(item.get("title")) or "Untitled defect",
        "status": clean_line(item.get("status")) or "UNVERIFIED",
        "confidence": clean_block(item.get("confidence")),
        "environment": clean_block(item.get("environment")),
        "root_cause": clean_block(
            item.get("root_cause") or item.get("rootcause") or item.get("summary") or ""
        ),
        "evidence": clean_block(item.get("evidence") or item.get("observed") or ""),
        "workaround": clean_block(item.get("workaround") or item.get("mitigation") or ""),
        "source": source,
    }


def normalize_hypothesis(item: Any, source_label: str) -> dict[str, str]:
    if isinstance(item, str):
        item = {"title": item}
    if not isinstance(item, dict):
        return {
            "title": clean_line(str(item)),
            "status": "UNVERIFIED",
            "detail": "",
            "source": source_label,
        }
    return {
        "title": clean_line(item.get("title") or item.get("name")) or "Untitled hypothesis",
        "status": clean_line(item.get("status")) or "UNVERIFIED",
        "detail": clean_block(item.get("detail") or item.get("description") or ""),
        "source": clean_block(item.get("source")) or source_label,
    }


def build_metadata(meta_docs: list[tuple[str, dict[str, Any]]]) -> dict[str, Any]:
    """Combine metadata documents with embedded defaults, keeping sources explicit."""
    if not meta_docs:
        return {
            "confirmed_defects": copy.deepcopy(EMBEDDED_DEFECTS),
            "hypotheses": copy.deepcopy(EMBEDDED_HYPOTHESES),
            "defects_from_metadata": False,
            "hypotheses_from_metadata": False,
            "defects_source": EMBEDDED_DEFECT_SOURCE,
            "hypotheses_source": EMBEDDED_HYPOTHESIS_SOURCE,
            "synthetic": False,
        }

    defects: list[dict[str, str]] = []
    hypotheses: list[dict[str, str]] = []
    labels: list[str] = []
    synthetic = False

    for label, data in meta_docs:
        labels.append(label)
        if data.get("synthetic") is True:
            synthetic = True
        raw_defects = data.get("confirmed_defects")
        if raw_defects is None:
            raw_defects = data.get("defects")
        if raw_defects is None:
            raw_defects = data.get("confirmed_defect")
        if isinstance(raw_defects, dict):
            raw_defects = [raw_defects]
        if isinstance(raw_defects, list):
            for item in raw_defects:
                defects.append(normalize_defect(item, label))
        raw_hyps = data.get("hypotheses")
        if isinstance(raw_hyps, dict):
            raw_hyps = [raw_hyps]
        if isinstance(raw_hyps, list):
            for item in raw_hyps:
                hypotheses.append(normalize_hypothesis(item, label))

    labels_text = ", ".join(labels)
    defects_from_meta = bool(defects)
    hyps_from_meta = bool(hypotheses)
    if not defects:
        defects = copy.deepcopy(EMBEDDED_DEFECTS)
    if not hypotheses:
        hypotheses = copy.deepcopy(EMBEDDED_HYPOTHESES)

    return {
        "confirmed_defects": defects,
        "hypotheses": hypotheses,
        "defects_from_metadata": defects_from_meta,
        "hypotheses_from_metadata": hyps_from_meta,
        "defects_source": (
            f"Metadata file: {labels_text}" if defects_from_meta else EMBEDDED_DEFECT_SOURCE
        ),
        "hypotheses_source": (
            f"Metadata file: {labels_text}" if hyps_from_meta else EMBEDDED_HYPOTHESIS_SOURCE
        ),
        "synthetic": synthetic,
    }


def parse_experiments(text: str) -> list[dict[str, Any]]:
    """Parse the simple EXP-xxxx structure used by EXPERIMENTS.md."""
    lines = text.replace("\r\n", "\n").replace("\r", "\n").split("\n")
    experiments: list[dict[str, Any]] = []
    current: dict[str, Any] | None = None
    last_key: str | None = None

    for line in lines:
        heading = re.match(r"^##\s+(.+?)\s*$", line)
        if heading:
            title = heading.group(1).strip()
            exp_match = re.match(r"^(EXP-\d+)\b\s*[:\-\u2013\u2014]*\s*(.*)$", title)
            if exp_match:
                current = {
                    "id": exp_match.group(1),
                    "title": exp_match.group(2).strip(),
                    "fields": {},
                }
                experiments.append(current)
                last_key = None
            else:
                current = None
                last_key = None
            continue
        if current is None:
            continue
        field = re.match(r"^\s*-\s+\*\*(.+?):\*\*\s*(.*)$", line)
        if field:
            key = re.sub(r"\s+", " ", field.group(1).strip().lower())
            current["fields"][key] = field.group(2).strip()
            last_key = key
            continue
        if not line.strip():
            last_key = None
            continue
        if last_key is not None:
            current["fields"][last_key] = (
                current["fields"][last_key] + "\n" + re.sub(r"^\s*", "", line)
            ).strip()
    return experiments


def parse_decision_text(text: str) -> tuple[str, str]:
    """Split an experiment decision into (token, remaining text)."""
    cleaned = clean_block(text)
    if not cleaned:
        return "PENDING", ""
    match = re.match(
        r"^\s*\**\s*(KEEP|REVERT|INVESTIGATE|CONFIRMED|REJECTED|PENDING)\b[\s.:;*\-]*",
        cleaned,
        flags=re.I,
    )
    if match:
        return match.group(1).upper(), cleaned[match.end() :].strip()
    first = re.split(r"[\s.:;*\-]+", cleaned, maxsplit=1)[0]
    token = first.upper() if first else "PENDING"
    rest = cleaned[len(first) :].lstrip(" .:;*-")
    return token, rest


def read_experiments_file(path: Path) -> tuple[list[dict[str, Any]], str]:
    try:
        text = path.read_text(encoding="utf-8-sig")
    except OSError as exc:
        raise InputError(f"cannot read {display_path(path)}: {exc.strerror or exc}") from exc
    return parse_experiments(text), display_path(path)


def load_inputs(
    raw_inputs: list[str],
    explicit_experiments: str | None,
    explicit_metadata: str | None,
) -> dict[str, Any]:
    runs: list[dict[str, Any]] = []
    summary_files: list[str] = []
    meta_docs: list[tuple[str, dict[str, Any]]] = []
    experiment_sources: list[tuple[list[dict[str, Any]], str]] = []
    warnings: list[str] = []
    json_files_scanned = 0
    json_files_unrecognized: list[str] = []

    for raw in raw_inputs:
        path = Path(raw)
        if not path.exists():
            raise InputError(f"input path not found: {sanitize_text(raw)}")
        if path.is_dir():
            json_paths = sorted(p for p in path.rglob("*.json") if p.is_file())
            for json_path in json_paths:
                json_files_scanned += 1
                label = display_path(json_path)
                try:
                    data = load_json(json_path)
                except InputError as exc:
                    warnings.append(f"invalid JSON skipped: {sanitize_text(str(exc))}")
                    continue
                if is_metadata_doc(data):
                    meta_docs.append((label, data))
                    continue
                raw_runs = extract_runs(data)
                if raw_runs is None:
                    json_files_unrecognized.append(label)
                    continue
                if isinstance(data, list) and not data:
                    summary_files.append(label)
                    continue
                valid = False
                for item in raw_runs:
                    if isinstance(item, dict) and any(key in item for key in RUN_MARKER_KEYS):
                        runs.append(normalize_run(item, label))
                        valid = True
                if valid or (isinstance(data, dict) and data.get("schema") == SUMMARY_SCHEMA):
                    summary_files.append(label)
                else:
                    json_files_unrecognized.append(label)
            for md_path in sorted(
                p
                for p in path.rglob("*")
                if p.is_file() and p.name.lower() == "experiments.md"
            ):
                experiment_sources.append(read_experiments_file(md_path))
        elif path.is_file():
            suffix = path.suffix.lower()
            label = display_path(path)
            if suffix == ".json":
                json_files_scanned += 1
                data = load_json(path)
                if is_metadata_doc(data):
                    meta_docs.append((label, data))
                else:
                    raw_runs = extract_runs(data)
                    if raw_runs is None:
                        json_files_unrecognized.append(label)
                    else:
                        if isinstance(data, list) and not data:
                            summary_files.append(label)
                        valid = False
                        for item in raw_runs:
                            if isinstance(item, dict) and any(
                                key in item for key in RUN_MARKER_KEYS
                            ):
                                runs.append(normalize_run(item, label))
                                valid = True
                        if valid or (
                            isinstance(data, dict) and data.get("schema") == SUMMARY_SCHEMA
                        ):
                            summary_files.append(label)
                        else:
                            json_files_unrecognized.append(label)
            elif suffix == ".md":
                experiment_sources.append(read_experiments_file(path))
            else:
                raise InputError(
                    f"unsupported input file type (expected .json or .md): {label}"
                )

    if explicit_experiments:
        exp_path = Path(explicit_experiments)
        if not exp_path.is_file():
            raise InputError(f"experiments file not found: {sanitize_text(explicit_experiments)}")
        experiment_sources = [read_experiments_file(exp_path)]

    if explicit_metadata:
        meta_path = Path(explicit_metadata)
        if not meta_path.is_file():
            raise InputError(f"metadata file not found: {sanitize_text(explicit_metadata)}")
        data = load_json(meta_path)
        if not isinstance(data, dict):
            raise InputError(
                f"metadata file must contain a JSON object: {display_path(meta_path)}"
            )
        meta_docs = [(display_path(meta_path), data)]

    # EXPERIMENTS.md is optional: fall back to the repository-root file if no
    # experiments file was supplied or discovered in the inputs.
    if not experiment_sources:
        repo_experiments = REPO_ROOT / "EXPERIMENTS.md"
        if repo_experiments.is_file():
            parsed, _ = read_experiments_file(repo_experiments)
            experiment_sources.append((parsed, "EXPERIMENTS.md (repository-root default)"))

    experiments: list[dict[str, Any]] = []
    experiment_labels: list[str] = []
    for parsed, label in experiment_sources:
        experiments.extend(parsed)
        experiment_labels.append(label)

    # Deduplicate identical experiments when the same file is passed twice.
    seen: set[tuple[str, str]] = set()
    unique_experiments: list[dict[str, Any]] = []
    for exp in experiments:
        key = (exp["id"], exp["title"])
        if key in seen:
            continue
        seen.add(key)
        unique_experiments.append(exp)

    # Deterministic ordering: config then run_id then source.
    runs.sort(
        key=lambda r: (
            str(r["config"]).lower(),
            str(r["run_id"]).lower(),
            str(r["source_path"]).lower(),
        )
    )
    for idx, run in enumerate(runs):
        run["index"] = idx

    metadata = build_metadata(meta_docs)

    if json_files_unrecognized:
        preview = "; ".join(json_files_unrecognized[:5])
        extra = (
            f" (+{len(json_files_unrecognized) - 5} more)"
            if len(json_files_unrecognized) > 5
            else ""
        )
        warnings.append(f"unrecognized JSON skipped: {preview}{extra}")

    return {
        "runs": runs,
        "summary_files": summary_files,
        "json_files_scanned": json_files_scanned,
        "json_files_unrecognized": json_files_unrecognized,
        "metadata": metadata,
        "experiments": unique_experiments,
        "experiments_label": ", ".join(experiment_labels),
        "warnings": warnings,
    }


# ---------------------------------------------------------------------------
# HTML rendering
# ---------------------------------------------------------------------------

CSS = r"""
:root {
  --bg: #070d1a;
  --bg-soft: #0b1427;
  --panel: #101a30;
  --panel-2: #15213b;
  --panel-3: #1b2947;
  --border: #253656;
  --border-soft: rgba(148, 163, 184, 0.16);
  --text: #e7eef9;
  --muted: #97a9c3;
  --faint: #71839f;
  --accent: #5aa7ff;
  --accent-2: #a78bfa;
  --green: #4ade80;
  --green-bg: rgba(34, 197, 94, 0.15);
  --red: #f87171;
  --red-bg: rgba(248, 113, 113, 0.15);
  --amber: #fbbf24;
  --amber-bg: rgba(251, 191, 36, 0.15);
  --purple: #c084fc;
  --purple-bg: rgba(168, 85, 247, 0.16);
  --neutral-bg: rgba(148, 163, 184, 0.15);
  --radius: 14px;
  --mono: ui-monospace, SFMono-Regular, Consolas, "Liberation Mono", Menlo, monospace;
  --sans: "Segoe UI", system-ui, -apple-system, BlinkMacSystemFont, Roboto, "Helvetica Neue", Arial, sans-serif;
}
* { box-sizing: border-box; }
[hidden] { display: none !important; }
html { scroll-behavior: smooth; }
body {
  margin: 0;
  min-height: 100vh;
  font-family: var(--sans);
  font-size: 15px;
  line-height: 1.55;
  color: var(--text);
  background:
    radial-gradient(1100px 560px at 8% -8%, #14284d 0%, transparent 62%),
    radial-gradient(900px 480px at 100% 0%, #1d1740 0%, transparent 56%),
    var(--bg);
}
a { color: var(--accent); text-decoration: none; }
a:hover { text-decoration: underline; }
code, pre, .mono { font-family: var(--mono); }
code {
  background: rgba(148, 163, 184, 0.13);
  border: 1px solid rgba(148, 163, 184, 0.12);
  border-radius: 5px;
  padding: 0.08em 0.36em;
  font-size: 0.88em;
  word-break: break-word;
}
pre {
  margin: 10px 0 0;
  padding: 14px 16px;
  background: #07101f;
  border: 1px solid var(--border);
  border-radius: 10px;
  overflow-x: auto;
  font-size: 12.5px;
  line-height: 1.55;
}
pre code { background: none; border: 0; padding: 0; font-size: inherit; }
h1, h2, h3, h4 { line-height: 1.25; letter-spacing: -0.01em; }
h2 { margin: 0 0 6px; font-size: 1.35rem; }
h3 { margin: 0 0 8px; font-size: 1.05rem; }
p { margin: 0.45em 0; }
.skip-link {
  position: absolute; left: -9999px; top: 0; z-index: 100;
  background: var(--accent); color: #04101f; padding: 8px 12px; border-radius: 8px; font-weight: 700;
}
.skip-link:focus { left: 12px; top: 12px; }
.wrap { max-width: 1480px; margin: 0 auto; padding: 0 24px; }
.hero {
  padding: 32px 0 20px;
  border-bottom: 1px solid var(--border-soft);
  background: linear-gradient(180deg, rgba(16, 26, 48, 0.72), rgba(7, 13, 26, 0));
}
.hero-top { display: flex; align-items: flex-start; justify-content: space-between; gap: 18px; flex-wrap: wrap; }
.brand { display: flex; align-items: center; gap: 12px; margin-bottom: 10px; }
.brand-mark {
  width: 40px; height: 40px; border-radius: 11px; flex: 0 0 auto;
  display: grid; place-items: center; font-weight: 800; font-size: 15px; color: #fff;
  background: linear-gradient(135deg, #4ea1ff, #8b5cf6);
  box-shadow: 0 6px 20px rgba(79, 70, 229, 0.35);
}
.eyebrow { font-size: 11px; font-weight: 700; letter-spacing: 0.12em; text-transform: uppercase; color: var(--accent); }
h1 { margin: 2px 0 6px; font-size: clamp(1.55rem, 3vw, 2.15rem); }
.subtitle { margin: 0; color: var(--muted); max-width: 860px; }
.meta-row { display: flex; flex-wrap: wrap; gap: 8px; margin-top: 12px; }
.pill {
  display: inline-flex; align-items: center; gap: 6px;
  padding: 4px 10px; border-radius: 999px; font-size: 12px;
  background: var(--panel-2); border: 1px solid var(--border); color: var(--muted);
}
.pill strong { color: var(--text); font-weight: 600; }
.toc { display: flex; flex-wrap: wrap; gap: 6px 14px; margin-top: 18px; font-size: 13px; }
.toc a { color: var(--muted); }
.toc a:hover { color: var(--text); }
main { padding: 22px 0 40px; }
section.panel {
  margin: 0 0 20px; padding: 20px 22px;
  background: linear-gradient(180deg, rgba(21, 33, 59, 0.92), rgba(16, 26, 48, 0.92));
  border: 1px solid var(--border);
  border-radius: var(--radius);
  box-shadow: 0 12px 32px rgba(2, 6, 23, 0.25);
}
.panel-head { display: flex; align-items: baseline; justify-content: space-between; gap: 14px; flex-wrap: wrap; margin-bottom: 12px; }
.panel-head p { margin: 0; }
.muted { color: var(--muted); }
.faint { color: var(--faint); }
.small { font-size: 12.5px; }
.banner {
  display: flex; gap: 12px; align-items: flex-start;
  margin: 0 0 16px; padding: 12px 15px; border-radius: 11px;
  border: 1px solid var(--border); background: var(--panel-2); color: var(--text);
}
.banner strong { display: block; }
.banner.warn { border-color: rgba(251, 191, 36, 0.45); background: var(--amber-bg); }
.banner.fixture { border-color: rgba(192, 132, 252, 0.5); background: var(--purple-bg); }
.banner.ok { border-color: rgba(74, 222, 128, 0.4); background: var(--green-bg); }
.banner p { margin: 2px 0 0; color: var(--muted); }
.cards { display: grid; grid-template-columns: repeat(auto-fit, minmax(205px, 1fr)); gap: 12px; }
.card {
  padding: 14px 16px; border-radius: 12px; border: 1px solid var(--border);
  background: linear-gradient(160deg, rgba(27, 41, 71, 0.9), rgba(16, 26, 48, 0.92));
  min-height: 108px; display: flex; flex-direction: column; justify-content: space-between;
}
.card-label { font-size: 11.5px; font-weight: 700; letter-spacing: 0.08em; text-transform: uppercase; color: var(--muted); }
.card-value { margin: 5px 0 3px; font-size: 1.55rem; font-weight: 750; letter-spacing: -0.02em; overflow-wrap: anywhere; }
.card-value.small-value { font-size: 1.08rem; }
.card-sub { font-size: 12px; color: var(--muted); overflow-wrap: anywhere; }
.card-chips { display: flex; flex-wrap: wrap; gap: 5px; margin-top: 4px; }
.empty-state {
  padding: 26px 22px; border-radius: 12px; text-align: left;
  border: 1px dashed rgba(148, 163, 184, 0.45);
  background: rgba(11, 20, 39, 0.6);
}
.empty-state h3 { margin: 0 0 6px; font-size: 1.25rem; }
.empty-state p { color: var(--muted); max-width: 900px; }
.filters {
  display: grid; grid-template-columns: repeat(auto-fit, minmax(165px, 1fr)); gap: 10px;
  align-items: end; margin: 4px 0 14px; padding: 13px 14px;
  border: 1px solid var(--border); border-radius: 12px; background: rgba(9, 17, 34, 0.55);
}
.filter-field { display: flex; flex-direction: column; gap: 4px; min-width: 0; }
.filter-field label { font-size: 11.5px; font-weight: 700; letter-spacing: 0.06em; text-transform: uppercase; color: var(--muted); }
select, button {
  font: inherit; color: var(--text); background: var(--panel-2);
  border: 1px solid var(--border); border-radius: 8px; padding: 7px 9px; min-height: 36px;
}
select { width: 100%; min-width: 0; }
select:focus-visible, button:focus-visible, a:focus-visible { outline: 2px solid var(--accent); outline-offset: 2px; }
button { cursor: pointer; }
button:hover:not(:disabled) { border-color: var(--accent); }
button:disabled, select:disabled { opacity: 0.5; cursor: not-allowed; }
.filter-reset { display: flex; align-items: end; }
.filter-reset button { width: 100%; font-weight: 600; }
.chart-block { margin: 4px 0 16px; }
.chart-toolbar { display: flex; align-items: center; justify-content: space-between; gap: 12px; flex-wrap: wrap; margin-bottom: 8px; }
.chart-toolbar h3 { margin: 0; }
.segmented { display: inline-flex; border: 1px solid var(--border); border-radius: 9px; overflow: hidden; background: var(--panel-2); }
.segmented button { border: 0; border-radius: 0; min-height: 32px; padding: 5px 12px; font-size: 12.5px; font-weight: 600; background: transparent; color: var(--muted); }
.segmented button + button { border-left: 1px solid var(--border); }
.segmented button.active { background: rgba(90, 167, 255, 0.18); color: var(--text); }
.canvas-scroll {
  overflow-x: auto; border: 1px solid var(--border); border-radius: 11px;
  background: #091223; padding: 8px; min-height: 180px;
}
#perf-chart { display: block; max-width: none; }
.legend { display: flex; flex-wrap: wrap; gap: 6px 14px; margin-top: 8px; font-size: 12px; color: var(--muted); }
.legend-item { display: inline-flex; align-items: center; gap: 6px; }
.swatch { width: 10px; height: 10px; border-radius: 3px; display: inline-block; }
.table-scroll { overflow-x: auto; border: 1px solid var(--border); border-radius: 11px; }
table { width: 100%; border-collapse: collapse; font-size: 12.5px; min-width: 1180px; }
thead th {
  position: sticky; top: 0; z-index: 2; text-align: left; white-space: nowrap;
  padding: 9px 10px; background: #14213a; color: #c7d5ea;
  border-bottom: 1px solid var(--border); font-size: 11.5px; letter-spacing: 0.03em;
}
tbody td { padding: 9px 10px; border-bottom: 1px solid var(--border-soft); vertical-align: top; }
tbody tr:last-child td { border-bottom: 0; }
tbody tr.run-row:nth-child(even) td { background: rgba(148, 163, 184, 0.03); }
td.num, th.num { text-align: right; font-variant-numeric: tabular-nums; white-space: nowrap; }
td.pending, .pending { color: var(--faint); }
.cell-main { font-weight: 600; color: var(--text); }
.cell-sub { display: block; margin-top: 2px; font-size: 11.5px; color: var(--muted); overflow-wrap: anywhere; }
.clip { display: inline-block; max-width: 210px; overflow: hidden; text-overflow: ellipsis; white-space: nowrap; vertical-align: bottom; }
.badge {
  display: inline-flex; align-items: center; padding: 2px 8px; border-radius: 999px;
  font-size: 11px; font-weight: 750; letter-spacing: 0.035em; line-height: 1.55;
  border: 1px solid transparent; white-space: nowrap; max-width: 100%; overflow: hidden;
  text-overflow: ellipsis; vertical-align: middle;
}
.badge-green { color: var(--green); background: var(--green-bg); border-color: rgba(74, 222, 128, 0.32); }
.badge-red { color: var(--red); background: var(--red-bg); border-color: rgba(248, 113, 113, 0.32); }
.badge-amber { color: var(--amber); background: var(--amber-bg); border-color: rgba(251, 191, 36, 0.32); }
.badge-purple { color: var(--purple); background: var(--purple-bg); border-color: rgba(192, 132, 252, 0.32); }
.badge-neutral { color: #cbd5e1; background: var(--neutral-bg); border-color: rgba(148, 163, 184, 0.26); }
.badge-legend { display: flex; flex-wrap: wrap; gap: 8px; align-items: center; margin: 0 0 12px; }
.defect-card, .experiment-card, .hyp-card {
  border: 1px solid var(--border); border-radius: 12px; padding: 16px 18px;
  background: rgba(9, 17, 34, 0.5);
}
.defect-card + .defect-card, .experiment-card + .experiment-card, .hyp-card + .hyp-card { margin-top: 12px; }
.defect-head, .experiment-head { display: flex; justify-content: space-between; align-items: flex-start; gap: 12px; flex-wrap: wrap; margin-bottom: 8px; }
.defect-head h3, .experiment-head h3 { margin: 2px 0 0; }
.kv { margin: 8px 0 0; display: grid; gap: 8px; }
.kv > div { display: grid; grid-template-columns: minmax(135px, 190px) 1fr; gap: 10px; }
.kv dt { color: var(--muted); font-size: 12px; font-weight: 700; letter-spacing: 0.04em; text-transform: uppercase; padding-top: 2px; }
.kv dd { margin: 0; overflow-wrap: anywhere; }
.source-note {
  margin: 0 0 12px; padding: 9px 12px; border-radius: 9px;
  border: 1px solid var(--border); background: rgba(9, 17, 34, 0.5);
  color: var(--muted); font-size: 12.5px;
}
.source-note strong { color: var(--text); }
.grid-2 { display: grid; grid-template-columns: repeat(auto-fit, minmax(300px, 1fr)); gap: 14px; }
.hyp-grid { display: grid; gap: 12px; }
.hyp-card p { color: var(--muted); margin: 6px 0 0; }
.arch-flow { display: flex; flex-wrap: wrap; align-items: stretch; gap: 8px; margin: 4px 0 16px; }
.arch-node {
  flex: 1 1 140px; min-width: 135px; padding: 11px 12px; border-radius: 11px;
  border: 1px solid var(--border); background: rgba(9, 17, 34, 0.6);
  display: flex; flex-direction: column; gap: 3px;
}
.arch-node strong { font-size: 12.5px; }
.arch-node span { font-size: 11.5px; color: var(--muted); overflow-wrap: anywhere; }
.arch-node.accent { border-color: rgba(90, 167, 255, 0.55); background: rgba(90, 167, 255, 0.09); }
.arch-arrow { display: grid; place-items: center; color: var(--faint); font-weight: 800; font-size: 16px; flex: 0 0 auto; padding: 0 1px; }
ul.clean, ol.clean { margin: 6px 0 0; padding-left: 21px; }
ul.clean li, ol.clean li { margin: 5px 0; color: var(--muted); }
ul.clean li strong, ol.clean li strong { color: var(--text); }
.config-table { width: 100%; min-width: 0; font-size: 13px; }
.config-table th, .config-table td { text-align: left; padding: 7px 10px; border-bottom: 1px solid var(--border-soft); }
.config-table th { background: transparent; color: var(--muted); }
footer { padding: 18px 0 34px; border-top: 1px solid var(--border-soft); color: var(--muted); font-size: 12.5px; }
footer p { margin: 4px 0; }
@media (max-width: 760px) {
  .wrap { padding: 0 14px; }
  section.panel { padding: 16px 14px; }
  .kv > div { grid-template-columns: 1fr; gap: 2px; }
  .arch-arrow { transform: rotate(90deg); width: 100%; }
  .arch-flow { flex-direction: column; }
}
@media print {
  body { background: #fff; color: #111; }
  section.panel { box-shadow: none; break-inside: avoid; }
  .filters, .segmented, .toc { display: none; }
}
"""

JS = r"""
(function () {
  "use strict";
  var canvas = document.getElementById("perf-chart");
  var dataEl = document.getElementById("arcgl-data");
  if (!canvas || !dataEl) { return; }
  var payload;
  try { payload = JSON.parse(dataEl.textContent || "{}"); } catch (err) { return; }
  var runs = Array.isArray(payload.runs) ? payload.runs : [];
  if (!runs.length) { return; }
  var ctx = canvas.getContext("2d");
  if (!ctx) { return; }
  var rows = Array.prototype.slice.call(document.querySelectorAll("#runs-table tbody tr.run-row"));
  var emptyRow = document.getElementById("filter-empty");
  var selects = ["gpu", "driver", "branch", "config", "decision"]
    .map(function (id) { return document.getElementById("filter-" + id); })
    .filter(function (el) { return !!el; });
  var resetBtn = document.getElementById("filters-reset");
  var metric = "fps";
  var metricFps = document.getElementById("metric-fps");
  var metricFt = document.getElementById("metric-ft");
  var chartTitle = document.getElementById("chart-title");
  var legendEl = document.getElementById("chart-legend");
  var visibleCount = document.getElementById("visible-count");

  function truncate(text, max) {
    text = String(text == null ? "" : text);
    return text.length <= max ? text : text.slice(0, Math.max(0, max - 3)).trim() + "...";
  }

  function niceCeil(value) {
    if (!(value > 0)) { return 1; }
    var exp = Math.floor(Math.log10(value));
    var base = Math.pow(10, exp);
    var n = value / base;
    var steps = [1, 1.2, 1.5, 2, 2.5, 3, 4, 5, 6, 8, 10];
    for (var i = 0; i < steps.length; i++) {
      if (n <= steps[i] + 1e-9) { return steps[i] * base; }
    }
    return 10 * base;
  }

  function seriesFor(mode) {
    if (mode === "ft") {
      return [
        { key: "p50", label: "p50 (ms)", color: "#34d399" },
        { key: "p95", label: "p95 (ms)", color: "#fbbf24" },
        { key: "p99", label: "p99 (ms)", color: "#fb7185" },
        { key: "p999", label: "p99.9 (ms)", color: "#c084fc" }
      ];
    }
    return [
      { key: "avg", label: "Avg FPS", color: "#4ea1ff" },
      { key: "median", label: "Median FPS", color: "#a78bfa" },
      { key: "low_1pct", label: "1% low", color: "#fbbf24" },
      { key: "low_0_1pct", label: "0.1% low", color: "#f87171" }
    ];
  }

  function currentFilters() {
    var filters = {};
    selects.forEach(function (sel) {
      if (sel.value) { filters[sel.getAttribute("data-filter")] = sel.value; }
    });
    return filters;
  }

  function visibleRuns() {
    var filters = currentFilters();
    var keys = Object.keys(filters);
    return runs.filter(function (run) {
      var rf = run.filters || {};
      for (var i = 0; i < keys.length; i++) {
        var key = keys[i];
        if (String(rf[key] == null ? "" : rf[key]) !== filters[key]) { return false; }
      }
      return true;
    });
  }

  function updateLegend(series) {
    if (!legendEl) { return; }
    legendEl.textContent = "";
    series.forEach(function (item) {
      var wrap = document.createElement("span");
      wrap.className = "legend-item";
      var swatch = document.createElement("span");
      swatch.className = "swatch";
      swatch.style.background = item.color;
      var label = document.createElement("span");
      label.textContent = item.label;
      wrap.appendChild(swatch);
      wrap.appendChild(label);
      legendEl.appendChild(wrap);
    });
  }

  function drawMessage(message) {
    var width = Math.max(640, canvas.parentElement ? canvas.parentElement.clientWidth - 18 : 900);
    var height = 300;
    var dpr = Math.min(window.devicePixelRatio || 1, 2);
    canvas.width = Math.round(width * dpr);
    canvas.height = Math.round(height * dpr);
    canvas.style.width = width + "px";
    canvas.style.height = height + "px";
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, width, height);
    ctx.fillStyle = "#97a9c3";
    ctx.font = "600 14px 'Segoe UI', system-ui, sans-serif";
    ctx.textAlign = "center";
    ctx.textBaseline = "middle";
    ctx.fillText(message, width / 2, height / 2);
  }

  function drawChart() {
    var visible = visibleRuns();
    var series = seriesFor(metric);
    updateLegend(series);
    var unit = metric === "ft" ? "milliseconds" : "FPS";
    canvas.setAttribute("aria-label", payload.titleAttr + " - " + (metric === "ft" ? "frametime" : "FPS") + " chart for " + visible.length + " visible run(s)");
    if (!visible.length) {
      drawMessage("No runs match the current filters.");
      return;
    }
    var wrap = canvas.parentElement;
    var available = wrap ? Math.max(640, wrap.clientWidth - 18) : 960;
    var groupWidth = 118;
    var left = 64, right = 24, top = 30, bottom = 88;
    var width = Math.max(available, left + right + visible.length * groupWidth);
    var height = 346;
    var plotW = width - left - right;
    var plotH = height - top - bottom;
    var plotBottom = top + plotH;
    var dpr = Math.min(window.devicePixelRatio || 1, 2);
    canvas.width = Math.round(width * dpr);
    canvas.height = Math.round(height * dpr);
    canvas.style.width = width + "px";
    canvas.style.height = height + "px";
    ctx.setTransform(dpr, 0, 0, dpr, 0, 0);
    ctx.clearRect(0, 0, width, height);

    var maxVal = 0;
    visible.forEach(function (run) {
      var group = run[metric] || {};
      series.forEach(function (s) {
        var v = group[s.key];
        if (typeof v === "number" && isFinite(v) && v > maxVal) { maxVal = v; }
      });
    });

    ctx.textBaseline = "alphabetic";
    ctx.fillStyle = "#97a9c3";
    ctx.font = "600 11px 'Segoe UI', system-ui, sans-serif";
    ctx.textAlign = "left";
    ctx.fillText(metric === "ft" ? "Frametime (" + unit + ")" : "FPS (higher is better)", left, 18);

    if (!(maxVal > 0)) {
      ctx.fillStyle = "#97a9c3";
      ctx.font = "600 14px 'Segoe UI', system-ui, sans-serif";
      ctx.textAlign = "center";
      ctx.textBaseline = "middle";
      ctx.fillText("No numeric values reported for the visible runs.", width / 2, height / 2);
      return;
    }

    var topVal = niceCeil(maxVal * 1.08);
    var gridLines = 5;
    ctx.font = "11px 'Segoe UI', system-ui, sans-serif";
    for (var g = 0; g <= gridLines; g++) {
      var frac = g / gridLines;
      var val = topVal * frac;
      var y = plotBottom - frac * plotH;
      ctx.strokeStyle = "rgba(148, 163, 184, 0.16)";
      ctx.lineWidth = 1;
      ctx.beginPath();
      ctx.moveTo(left, Math.round(y) + 0.5);
      ctx.lineTo(width - right, Math.round(y) + 0.5);
      ctx.stroke();
      ctx.fillStyle = "#8ea1bd";
      ctx.textAlign = "right";
      ctx.textBaseline = "middle";
      var label = val >= 10 ? val.toFixed(0) : val.toFixed(1);
      ctx.fillText(label, left - 8, y);
    }

    var n = visible.length;
    var gW = plotW / n;
    var gap = 5;
    var sCount = series.length;
    var barW = Math.max(4, Math.min(18, (gW - 20 - gap * (sCount - 1)) / sCount));
    var groupInner = sCount * barW + (sCount - 1) * gap;

    visible.forEach(function (run, gi) {
      var gx = left + gi * gW + (gW - groupInner) / 2;
      var group = run[metric] || {};
      series.forEach(function (s, si) {
        var v = group[s.key];
        if (typeof v !== "number" || !isFinite(v) || v <= 0) { return; }
        var h = Math.max(1, (v / topVal) * plotH);
        var x = gx + si * (barW + gap);
        var y = plotBottom - h;
        ctx.fillStyle = s.color;
        ctx.fillRect(x, y, barW, h);
        if (n <= 9) {
          ctx.fillStyle = "#cbd5e1";
          ctx.font = "9px 'Segoe UI', system-ui, sans-serif";
          ctx.textAlign = "center";
          ctx.textBaseline = "alphabetic";
          var vLabel = metric === "ft" ? v.toFixed(1) : v.toFixed(0);
          ctx.fillText(vLabel, x + barW / 2, Math.max(top + 10, y - 4));
        }
      });
      var cx = left + gi * gW + gW / 2;
      ctx.textAlign = "center";
      ctx.textBaseline = "alphabetic";
      ctx.fillStyle = "#dbe6f7";
      ctx.font = "600 10px 'Segoe UI', system-ui, sans-serif";
      ctx.fillText(truncate(run.label, 15), cx, plotBottom + 17);
      ctx.fillStyle = "#8ea1bd";
      ctx.font = "9px 'Segoe UI', system-ui, sans-serif";
      ctx.fillText(truncate(run.config, 16), cx, plotBottom + 30);
      ctx.fillStyle = "#6f819d";
      ctx.fillText(truncate(run.decision || "", 17), cx, plotBottom + 42);
    });
  }

  function applyFilters() {
    var filters = currentFilters();
    var keys = Object.keys(filters);
    var shown = 0;
    rows.forEach(function (row) {
      var idx = Number(row.getAttribute("data-run-index"));
      var run = runs[idx];
      if (!run) { row.hidden = true; return; }
      var rf = run.filters || {};
      var match = true;
      for (var i = 0; i < keys.length; i++) {
        var key = keys[i];
        if (String(rf[key] == null ? "" : rf[key]) !== filters[key]) { match = false; break; }
      }
      row.hidden = !match;
      if (match) { shown++; }
    });
    if (emptyRow) { emptyRow.hidden = shown !== 0; }
    if (visibleCount) {
      visibleCount.textContent = "Showing " + shown + " of " + runs.length + " runs";
    }
    drawChart();
  }

  function setMetric(next) {
    metric = next === "ft" ? "ft" : "fps";
    if (metricFps && metricFt) {
      metricFps.classList.toggle("active", metric === "fps");
      metricFt.classList.toggle("active", metric === "ft");
      metricFps.setAttribute("aria-pressed", metric === "fps" ? "true" : "false");
      metricFt.setAttribute("aria-pressed", metric === "ft" ? "true" : "false");
    }
    if (chartTitle) {
      chartTitle.textContent = metric === "ft" ? "Frametime percentiles by run" : "FPS by run";
    }
    drawChart();
  }

  selects.forEach(function (sel) { sel.addEventListener("change", applyFilters); });
  if (resetBtn) {
    resetBtn.addEventListener("click", function () {
      selects.forEach(function (sel) { sel.value = ""; });
      applyFilters();
    });
  }
  if (metricFps) { metricFps.addEventListener("click", function () { setMetric("fps"); }); }
  if (metricFt) { metricFt.addEventListener("click", function () { setMetric("ft"); }); }

  var resizeTimer = null;
  window.addEventListener("resize", function () {
    if (resizeTimer) { window.clearTimeout(resizeTimer); }
    resizeTimer = window.setTimeout(drawChart, 120);
  });

  applyFilters();
})();
"""

MERMAID_SOURCE = """flowchart TD
    subgraph JVM["JVM process: isolated Prism lab instance"]
        MC["Minecraft 26.2 / Fabric"] --> MOD["Voxy + Sodium + Iris"]
        MOD --> LWJGL["LWJGL 3.4.1 - org.lwjgl.opengl.libname"]
        LWJGL -->|"wglGetProcAddress + GetProcAddress"| PROXY["arcgl_gl.dll"]
        PROXY --> CFG["arcgl.cfg + ARCGL_* env"]
        PROXY --> HW["hardware profile: Intel B580 / driver allowlist"]
        PROXY --> COMPAT["compatibility modules"]
        COMPAT --> FBC["Depth-clear workaround"]
        COMPAT --> IND["Indirect draw analysis / workaround"]
        PROXY --> PROF["optional buffered profiler"]
    end
    PROXY -->|"LoadLibraryExW absolute trusted path"| SYSOP["Genuine System32 opengl32.dll"]
    SYSOP --> ICD["Official Intel OpenGL ICD"]
    ICD --> B580["Intel Arc B580"]"""


def render_defects(metadata: dict[str, Any]) -> str:
    parts: list[str] = []
    if metadata["defects_from_metadata"]:
        source_tag = '<span class="badge badge-neutral">METADATA JSON</span>'
    else:
        source_tag = '<span class="badge badge-amber">EMBEDDED DEFAULTS</span>'
    parts.append(
        f'<p class="source-note">{source_tag} <strong>Source:</strong> '
        + esc(metadata["defects_source"])
        + "</p>"
    )
    for defect in metadata["confirmed_defects"]:
        rows: list[tuple[str, str]] = [
            ("Root cause / observed behavior", defect["root_cause"]),
            ("Evidence", defect["evidence"]),
            ("Workaround", defect["workaround"]),
            ("Confidence", defect["confidence"]),
            ("Environment", defect["environment"]),
            ("Source", defect["source"]),
        ]
        kv = "".join(
            f"<div><dt>{esc(label)}</dt><dd>{md_lite(value) if value else '&mdash;'}</dd></div>"
            for label, value in rows
            if value or label in ("Root cause / observed behavior", "Evidence", "Workaround")
        )
        parts.append(
            '<article class="defect-card">'
            '<div class="defect-head"><div>'
            f'<div class="eyebrow">{esc(defect["id"])}</div>'
            f"<h3>{esc(defect['title'])}</h3>"
            "</div>"
            f"{render_badge(defect['status'])}"
            "</div>"
            f'<dl class="kv">{kv}</dl>'
            "</article>"
        )
    return "\n".join(parts)


def render_hypotheses(metadata: dict[str, Any]) -> str:
    parts: list[str] = []
    if metadata["hypotheses_from_metadata"]:
        source_tag = '<span class="badge badge-neutral">METADATA JSON</span>'
    else:
        source_tag = '<span class="badge badge-amber">EMBEDDED DEFAULTS</span>'
    parts.append(
        f'<p class="source-note">{source_tag} <strong>Source:</strong> '
        + esc(metadata["hypotheses_source"])
        + "</p>"
    )
    cards: list[str] = []
    for hyp in metadata["hypotheses"]:
        detail = f'<p>{md_lite(hyp["detail"])}</p>' if hyp["detail"] else ""
        source = (
            f'<p class="small faint">Source: {esc(hyp["source"])}</p>' if hyp["source"] else ""
        )
        cards.append(
            '<article class="hyp-card">'
            '<div class="defect-head"><div>'
            f"<h3>{esc(hyp['title'])}</h3>"
            "</div>"
            f"{render_badge(hyp['status'])}"
            "</div>"
            f"{detail}{source}"
            "</article>"
        )
    parts.append(f'<div class="hyp-grid">{"".join(cards)}</div>')
    return "\n".join(parts)


EXPERIMENT_FIELD_ORDER = [
    "date",
    "hypothesis",
    "changed files",
    "environment",
    "method",
    "baseline / result",
    "baseline",
    "result",
    "variance",
    "correctness",
    "decision",
    "raw evidence",
]


def render_experiments(experiments: list[dict[str, Any]], label: str) -> str:
    parts: list[str] = []
    parts.append(
        '<div class="badge-legend" aria-label="Decision badge legend">'
        '<span class="small muted">Decision badges:</span> '
        '<span class="badge badge-green">KEEP</span> '
        '<span class="badge badge-red">REVERT</span> '
        '<span class="badge badge-amber">INVESTIGATE</span> '
        '<span class="badge badge-neutral">CONFIRMED</span> '
        '<span class="badge badge-purple">SYNTHETIC FIXTURE</span>'
        "</div>"
    )
    if label:
        parts.append(
            f'<p class="source-note"><strong>Experiment source:</strong> <code>{esc(label)}</code>'
            + (
                " (repository-root fallback)"
                if "repository-root" in label
                else ""
            )
            + "</p>"
        )
    if not experiments:
        parts.append(
            '<p class="muted">No experiment records loaded. Provide EXPERIMENTS.md via '
            "<code>--experiments</code> or place it in an input directory.</p>"
        )
        return "\n".join(parts)

    cards: list[str] = []
    for exp in experiments:
        fields: dict[str, str] = {k: clean_block(v) for k, v in exp["fields"].items()}
        order = list(EXPERIMENT_FIELD_ORDER)
        for key in fields:
            if key not in order:
                order.append(key)
        decision_text = fields.get("decision", "")
        token, rest = parse_decision_text(decision_text)
        rows_html: list[str] = []
        for key in order:
            if key not in fields:
                continue
            value = fields[key]
            pretty = key.replace("_", " ").capitalize()
            if key == "decision":
                badge = f'<span class="badge {badge_class(token)}">{esc(token)}</span>'
                body = f"{badge} {md_lite(rest) if rest else ''}".strip()
            else:
                body = md_lite(value) if value else "&mdash;"
            rows_html.append(f"<div><dt>{esc(pretty)}</dt><dd>{body}</dd></div>")
        badge_top = (
            f'<span class="badge {badge_class(token)}">{esc(token)}</span>'
            if "decision" in fields
            else render_badge("PENDING")
        )
        cards.append(
            '<article class="experiment-card">'
            '<div class="experiment-head">'
            f'<div><div class="eyebrow">{esc(exp["id"])}</div><h3>{esc(exp["title"] or "Untitled experiment")}</h3></div>'
            f"{badge_top}"
            "</div>"
            f'<dl class="kv">{"".join(rows_html)}</dl>'
            "</article>"
        )
    parts.append(f'<div class="grid-2">{"".join(cards)}</div>')
    return "\n".join(parts)


def filter_display(run: dict[str, Any], key: str) -> str:
    return str(run["filter_display"].get(key) or "PENDING")


def render_filter_select(key: str, label: str, runs: list[dict[str, Any]]) -> str:
    unique: dict[str, str] = {}
    for run in runs:
        disp = filter_display(run, key)
        unique.setdefault(disp.lower(), disp)
    options = ['<option value="">All</option>']
    for low in sorted(unique, key=lambda k: unique[k].lower()):
        options.append(f'<option value="{esc(low)}">{esc(unique[low])}</option>')
    disabled = " disabled" if not runs else ""
    return (
        '<div class="filter-field">'
        f'<label for="filter-{esc(key)}">{esc(label)}</label>'
        f'<select id="filter-{esc(key)}" data-filter="{esc(key)}"{disabled}>'
        + "".join(options)
        + "</select></div>"
    )


def build_cards(runs: list[dict[str, Any]], summary_file_count: int) -> str:
    cards: list[str] = []
    configs = sorted({r["config"] for r in runs}, key=str.lower)
    total = len(runs)
    cards.append(
        '<div class="card"><div class="card-label">Measured runs</div>'
        f'<div class="card-value">{total}</div>'
        f'<div class="card-sub">{len(configs)} configuration(s) &middot; {summary_file_count} summary file(s)</div></div>'
    )

    avg_pairs = [(r["fps"]["avg"], r) for r in runs if r["fps"]["avg"] is not None]
    if avg_pairs:
        best_val, best_run = max(avg_pairs, key=lambda pair: pair[0])
        low_val = min(val for val, _ in avg_pairs)
        if len(avg_pairs) == 1:
            range_text = "only one run reports fps.avg"
        else:
            range_text = f"range {fmt_num(low_val, 1)} to {fmt_num(best_val, 1)} across runs"
        cards.append(
            '<div class="card"><div class="card-label">Reported avg FPS range</div>'
            f'<div class="card-value">{fmt_num(best_val, 1)} <span class="small muted">max</span></div>'
            f'<div class="card-sub">{esc(range_text)} &middot; top: {esc(best_run["run_id"])} ({esc(best_run["config"])})</div></div>'
        )
    else:
        cards.append(
            '<div class="card"><div class="card-label">Reported avg FPS range</div>'
            '<div class="card-value">&mdash;</div>'
            '<div class="card-sub">pending measurement</div></div>'
        )

    def status_counts(getter: Any) -> tuple[int, int, int]:
        passed = failed = pending = 0
        for run in runs:
            val = getter(run)
            if val is None or (isinstance(val, str) and not val.strip()):
                pending += 1
                continue
            if isinstance(val, bool):
                passed += 1 if val else 0
                failed += 0 if val else 1
                continue
            upper = str(val).upper()
            if "FAIL" in upper or "REVERT" in upper or "REJECT" in upper:
                failed += 1
            elif "PASS" in upper or "OK" in upper or "KEEP" in upper or "TRUE" in upper:
                passed += 1
            else:
                pending += 1
        return passed, failed, pending

    for label, key in (("Correctness", "correctness"), ("Stability", "stability")):
        passed, failed, pending = status_counts(lambda r, k=key: r[k])
        if not runs:
            value = "&mdash;"
            sub = "pending measurement"
        else:
            value = f"{passed} PASS <span class=\"small muted\">/</span> {failed} FAIL"
            sub = f"{pending} pending / other"
        cards.append(
            f'<div class="card"><div class="card-label">{label}</div>'
            f'<div class="card-value small-value">{value}</div>'
            f'<div class="card-sub">{sub}</div></div>'
        )

    decision_counts = {"KEEP": 0, "REVERT": 0, "INVESTIGATE": 0, "PENDING": 0, "OTHER": 0}
    for run in runs:
        raw = run["decision"]
        if raw is None or not str(raw).strip():
            decision_counts["PENDING"] += 1
            continue
        upper = str(raw).upper()
        matched = False
        for token in ("KEEP", "REVERT", "INVESTIGATE"):
            if token in upper:
                decision_counts[token] += 1
                matched = True
                break
        if not matched:
            decision_counts["OTHER"] += 1
    if runs:
        chips = [
            f'<span class="badge badge-green">KEEP {decision_counts["KEEP"]}</span>',
            f'<span class="badge badge-red">REVERT {decision_counts["REVERT"]}</span>',
            f'<span class="badge badge-amber">INVESTIGATE {decision_counts["INVESTIGATE"]}</span>',
        ]
        if decision_counts["PENDING"]:
            chips.append(
                f'<span class="badge badge-neutral">PENDING {decision_counts["PENDING"]}</span>'
            )
        if decision_counts["OTHER"]:
            chips.append(
                f'<span class="badge badge-neutral">OTHER {decision_counts["OTHER"]}</span>'
            )
        cards.append(
            '<div class="card"><div class="card-label">Run decisions</div>'
            f'<div class="card-chips">{"".join(chips)}</div>'
            '<div class="card-sub">decisions reported in summary JSON</div></div>'
        )
    else:
        cards.append(
            '<div class="card"><div class="card-label">Run decisions</div>'
            '<div class="card-chips">'
            '<span class="badge badge-green">KEEP</span>'
            '<span class="badge badge-red">REVERT</span>'
            '<span class="badge badge-amber">INVESTIGATE</span>'
            "</div>"
            '<div class="card-sub">no runs loaded yet</div></div>'
        )
    return f'<div class="cards">{"".join(cards)}</div>'


def build_table_rows(runs: list[dict[str, Any]]) -> str:
    rows: list[str] = []
    for idx, run in enumerate(runs):
        commit = run["commit_sha"]
        commit_short = truncate(commit, 10) if commit else "pending"
        source_text = run["source_path"]
        settings_text = run["settings_text"]

        def text_cell(main: str, sub: str = "", *, title: str | None = None) -> str:
            title_attr = f' title="{esc(title if title is not None else (main + ((" - " + sub) if sub else "")))}"'
            sub_html = f'<span class="cell-sub">{esc(sub)}</span>' if sub else ""
            return f'<td class="wrap-cell"{title_attr}><span class="cell-main">{esc(main)}</span>{sub_html}</td>'

        run_cell = (
            f'<td><span class="cell-main">{esc(run["run_id"])}</span>'
            f'<span class="cell-sub mono">{esc(commit_short)} &middot; {esc(run["branch"])}</span></td>'
        )
        config_cell = (
            f'<td><span class="cell-main">{esc(run["config"])}</span>'
            + (
                f'<span class="cell-sub" title="{esc(settings_text)}">'
                f'<span class="clip">{esc(truncate(settings_text, 56))}</span></span>'
                if settings_text
                else ""
            )
            + (f'<span class="cell-sub">{esc(truncate(run["benchmark_version"], 40))}</span>' if run["benchmark_version"] else "")
            + "</td>"
        )
        gpu_cell = text_cell(run["gpu"])
        driver_cell = text_cell(run["driver"])
        fps_cells = "".join(
            f'<td class="num{" pending" if run["fps"][key] is None else ""}">{fmt_num(run["fps"][key], 1)}</td>'
            for key in FPS_KEYS
        )
        ft_cells = "".join(
            f'<td class="num{" pending" if run["frametime_ms"][key] is None else ""}">{fmt_num(run["frametime_ms"][key], 2)}</td>'
            for key in FRAMETIME_KEYS
        )
        cpu_cell = f'<td class="num{" pending" if run["cpu_time_ms"] is None else ""}">{fmt_num(run["cpu_time_ms"], 2)}</td>'
        gpu_time_cell = f'<td class="num{" pending" if run["gpu_time_ms"] is None else ""}">{fmt_num(run["gpu_time_ms"], 2)}</td>'
        vram_cell = f'<td class="num{" pending" if run["vram_mb"] is None else ""}">{fmt_vram(run["vram_mb"])}</td>'
        correctness_cell = f"<td>{render_badge(run['correctness'])}</td>"
        stability_cell = f"<td>{render_badge(run['stability'])}</td>"
        variance_text = run["variance_text"]
        variance_cell = (
            f'<td class="wrap-cell"><span class="clip" title="{esc(variance_text)}">{esc(truncate(variance_text, 40))}</span></td>'
            if variance_text
            else '<td class="pending">pending</td>'
        )
        decision_cell = f"<td>{render_badge(run['decision'])}</td>"
        notes = run["notes"]
        source_cell = (
            f'<td class="wrap-cell"><span class="clip mono" title="{esc(source_text)}">{esc(truncate(source_text, 42))}</span>'
            + (f'<span class="cell-sub" title="{esc(notes)}">{esc(truncate(notes, 52))}</span>' if notes else "")
            + "</td>"
        )
        row_attrs = " ".join(
            f'data-{key}="{esc(filter_display(run, key).lower())}"'
            for key in ("gpu", "driver", "branch", "config", "decision")
        )
        rows.append(
            f'<tr class="run-row" data-run-index="{idx}" {row_attrs}>'
            f"{run_cell}{config_cell}{gpu_cell}{driver_cell}{fps_cells}{ft_cells}"
            f"{cpu_cell}{gpu_time_cell}{vram_cell}{correctness_cell}{stability_cell}"
            f"{variance_cell}{decision_cell}{source_cell}</tr>"
        )
    if not rows:
        rows.append(
            '<tr id="filter-empty"><td colspan="20">No measured data yet. Add sanitized benchmark summaries and regenerate.</td></tr>'
        )
    else:
        rows.append(
            '<tr id="filter-empty" hidden><td colspan="20">No runs match the current filters.</td></tr>'
        )
    return "\n".join(rows)


def build_payload(runs: list[dict[str, Any]], title: str) -> str:
    payload_runs: list[dict[str, Any]] = []
    for run in runs:
        payload_runs.append(
            {
                "id": run["run_id"],
                "label": run["run_id"],
                "config": run["config"],
                "source": run["source_path"],
                "filters": {
                    key: filter_display(run, key).lower()
                    for key in ("gpu", "driver", "branch", "config", "decision")
                },
                "decision": filter_display(run, "decision"),
                "fps": {key: run["fps"][key] for key in FPS_KEYS},
                "frametime_ms": {key: run["frametime_ms"][key] for key in FRAMETIME_KEYS},
            }
        )
    payload = {"runs": payload_runs, "titleAttr": sanitize_text(title)}
    raw = json.dumps(payload, ensure_ascii=False, allow_nan=False)
    # Keep the inline JSON safe inside a <script> raw-text element.
    return raw.replace("&", "\\u0026").replace("<", "\\u003c").replace(">", "\\u003e")


def render_html(
    *,
    title: str,
    runs: list[dict[str, Any]],
    experiments: list[dict[str, Any]],
    experiments_label: str,
    metadata: dict[str, Any],
    summary_file_count: int,
    json_files_scanned: int,
    generated_at: str,
    warnings: list[str],
) -> str:
    clean_title = sanitize_text(title) or "ArcGL Performance Dashboard"
    has_data = bool(runs)
    synthetic = any(r["synthetic"] for r in runs) or bool(metadata.get("synthetic"))
    shown_meta = clean_title if clean_title != "ArcGL Performance Dashboard" else "ArcGL Performance Dashboard"

    # Summary / status banners
    banners: list[str] = []
    if synthetic:
        banners.append(
            '<div class="banner fixture" role="note"><div>'
            "<strong>Synthetic fixture data detected</strong>"
            "<p>This dashboard was generated from test fixtures and does not contain real hardware measurements. "
            "Do not use these values for performance claims.</p></div></div>"
        )
    if not has_data:
        banners.append(
            '<div class="banner" role="status"><div>'
            "<strong>No measured data yet</strong>"
            "<p>No benchmark summary runs were found in the selected inputs. "
            "All cards and tables show pending/dash values; nothing is estimated or invented.</p></div></div>"
        )
    elif has_data and not synthetic:
        banners.append(
            f'<div class="banner ok" role="status"><div><strong>{len(runs)} measured run(s) loaded</strong>'
            f"<p>Rendered only from sanitized summary JSON ({summary_file_count} file(s)). "
            "Raw logs, CSV files and screenshots remain local and are never embedded.</p></div></div>"
        )
    if warnings:
        banners.append(
            '<div class="banner warn" role="note"><div><strong>Generator warnings</strong>'
            "<p>"
            + "<br>".join(esc(w) for w in warnings[:8])
            + (f"<br>... (+{len(warnings) - 8} more, see stderr)" if len(warnings) > 8 else "")
            + "</p></div></div>"
        )

    # Benchmarks section
    empty_state = ""
    bench_hidden = ""
    if not has_data:
        bench_hidden = " hidden"
        empty_state = (
            '<div class="empty-state" role="status">'
            "<h3>No measured data yet</h3>"
            "<p>No benchmark summary JSON was found in the selected inputs. No numbers are generated or inferred. "
            "Add sanitized <code>arcgl.benchmark.summary.v1</code> summaries under <code>reports/benchmarks/</code> "
            "or pass <code>--input &lt;dir or file&gt;</code>, then regenerate.</p>"
            "<pre><code>python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html</code></pre>"
            "</div>"
        )

    filter_html = "".join(
        [
            render_filter_select("gpu", "GPU", runs),
            render_filter_select("driver", "Driver", runs),
            render_filter_select("branch", "Branch", runs),
            render_filter_select("config", "Config", runs),
            render_filter_select("decision", "Decision", runs),
            '<div class="filter-reset"><button type="button" id="filters-reset"'
            + (" disabled" if not runs else "")
            + ">Reset filters</button></div>",
        ]
    )

    benchmarks_section = f"""
<section id="benchmarks" class="panel" aria-labelledby="benchmarks-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Measured data</div>
      <h2 id="benchmarks-title">Benchmarks and frametimes</h2>
    </div>
    <span id="visible-count" class="muted small">Showing {len(runs)} of {len(runs)} runs</span>
  </div>
  {empty_state}
  <div id="benchmark-content"{bench_hidden}>
    <div class="filters" role="search" aria-label="Benchmark filters">
      {filter_html}
    </div>
    <div class="chart-block">
      <div class="chart-toolbar">
        <h3 id="chart-title">FPS by run</h3>
        <div class="segmented" role="group" aria-label="Chart metric">
          <button type="button" id="metric-fps" class="active" aria-pressed="true">FPS</button>
          <button type="button" id="metric-ft" aria-pressed="false">Frametime (ms)</button>
        </div>
      </div>
      <div class="canvas-scroll">
        <canvas id="perf-chart" width="960" height="346" role="img" aria-label="Bar chart of FPS and frametimes per benchmark run">FPS and frametime chart requires JavaScript; see the table below.</canvas>
      </div>
      <div id="chart-legend" class="legend" aria-live="polite"></div>
      <p class="small faint">Canvas chart drawn with inline JavaScript; missing values are drawn as no bar. Nothing is inferred.</p>
      <noscript><p class="small muted">JavaScript is disabled: the chart and filters are unavailable, but the table below lists every reported value.</p></noscript>
    </div>
    <div class="table-scroll">
      <table id="runs-table">
        <thead>
          <tr>
            <th scope="col">Run / commit / branch</th>
            <th scope="col">Config / settings</th>
            <th scope="col">GPU</th>
            <th scope="col">Driver</th>
            <th scope="col" class="num" title="Average FPS">FPS avg</th>
            <th scope="col" class="num" title="Median FPS">FPS med</th>
            <th scope="col" class="num" title="1% low FPS">1% low</th>
            <th scope="col" class="num" title="0.1% low FPS">0.1% low</th>
            <th scope="col" class="num" title="Frametime p50 in milliseconds">FT p50</th>
            <th scope="col" class="num" title="Frametime p95 in milliseconds">FT p95</th>
            <th scope="col" class="num" title="Frametime p99 in milliseconds">FT p99</th>
            <th scope="col" class="num" title="Frametime p99.9 in milliseconds">FT p99.9</th>
            <th scope="col" class="num" title="CPU frame time in milliseconds">CPU ms</th>
            <th scope="col" class="num" title="GPU frame time in milliseconds">GPU ms</th>
            <th scope="col" class="num" title="VRAM usage in MB">VRAM MB</th>
            <th scope="col">Correctness</th>
            <th scope="col">Stability</th>
            <th scope="col">Variance</th>
            <th scope="col">Decision</th>
            <th scope="col">Source / notes</th>
          </tr>
        </thead>
        <tbody>
{build_table_rows(runs)}
        </tbody>
      </table>
    </div>
  </div>
</section>"""

    defects_section = f"""
<section id="defects" class="panel" aria-labelledby="defects-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Confirmed findings</div>
      <h2 id="defects-title">Confirmed defect and root cause</h2>
    </div>
    <span class="small muted">Human-verified metadata; no live benchmark numbers</span>
  </div>
  {render_defects(metadata)}
</section>"""

    hypotheses_section = f"""
<section id="hypotheses" class="panel" aria-labelledby="hypotheses-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Open questions</div>
      <h2 id="hypotheses-title">Hypotheses and investigation backlog</h2>
    </div>
    <span class="small muted">Not confirmed findings</span>
  </div>
  {render_hypotheses(metadata)}
</section>"""

    experiments_section = f"""
<section id="experiments" class="panel" aria-labelledby="experiments-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">EXP records</div>
      <h2 id="experiments-title">Experiments and decisions</h2>
    </div>
    <span class="small muted">KEEP / REVERT / INVESTIGATE / CONFIRMED</span>
  </div>
  {render_experiments(experiments, experiments_label)}
</section>"""

    architecture_section = f"""
<section id="architecture" class="panel" aria-labelledby="architecture-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Design</div>
      <h2 id="architecture-title">Architecture</h2>
    </div>
    <span class="small muted">Native OpenGL execution; no translation layer</span>
  </div>
  <div class="arch-flow" aria-label="Static ArcGL data flow diagram">
    <div class="arch-node"><strong>Minecraft 26.2 / Fabric</strong><span>Voxy + Sodium + Iris in the JVM process</span></div>
    <div class="arch-arrow" aria-hidden="true">&rarr;</div>
    <div class="arch-node"><strong>LWJGL 3.4.1</strong><span>org.lwjgl.opengl.libname absolute path</span></div>
    <div class="arch-arrow" aria-hidden="true">&rarr;</div>
    <div class="arch-node accent"><strong>arcgl_gl.dll</strong><span>wglGetProcAddress + WGL exports; loader, hardware profile, compatibility modules, optional profiler</span></div>
    <div class="arch-arrow" aria-hidden="true">&rarr;</div>
    <div class="arch-node"><strong>Genuine System32 opengl32.dll</strong><span>loaded by absolute trusted path, never replaced</span></div>
    <div class="arch-arrow" aria-hidden="true">&rarr;</div>
    <div class="arch-node"><strong>Official Intel OpenGL ICD</strong><span>igxe2hpgicd64.dll</span></div>
    <div class="arch-arrow" aria-hidden="true">&rarr;</div>
    <div class="arch-node"><strong>Intel Arc B580</strong><span>official driver 32.0.101.8991</span></div>
  </div>
  <p class="small muted">Mermaid source (editable text, no Mermaid JavaScript required):</p>
  <pre class="mermaid" aria-label="ArcGL architecture Mermaid diagram source"><code>{esc(MERMAID_SOURCE)}</code></pre>
  <ul class="clean small">
    <li><strong>Loader:</strong> resolves the genuine System32 <code>opengl32.dll</code> by trusted absolute path with System32 search flags and verifies the module path.</li>
    <li><strong>Interception:</strong> LWJGL 3.4.1 accepts an absolute provider DLL via <code>-Dorg.lwjgl.opengl.libname</code>; ArcGL supplies <code>wglGetProcAddress</code> plus WGL exports and passes unknown names through unchanged.</li>
    <li><strong>Compatibility modules:</strong> independently gated workarounds (for example the verified depth-clear fallback); unverified flags default off and safe mode returns genuine pointers.</li>
    <li><strong>Profiler:</strong> optional buffered counters and timing; no per-call disk I/O.</li>
  </ul>
</section>"""

    methodology_section = """
<section id="methodology" class="panel" aria-labelledby="methodology-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">How values are produced</div>
      <h2 id="methodology-title">Methodology and metric definitions</h2>
    </div>
  </div>
  <div class="grid-2">
    <div>
      <h3>Measurement rules</h3>
      <ul class="clean small">
        <li>Only real runs on the target Intel Arc B580 with verified <code>GL_VENDOR</code> / <code>GL_RENDERER</code>; software renderers (GDI Generic, WARP, llvmpipe, SwiftShader) are rejected.</li>
        <li>At least five clean measured runs for important comparisons; warm up first and separate diagnostic passes from clean runs.</li>
        <li>Keep resolution, settings, seed, camera path, Java memory, paths and cache conditions fixed. Disable caps/VSync only in the dedicated test profile.</li>
        <li>Raw data stays local under <code>reports/local/</code>; only sanitized, commit-tied summaries are published.</li>
        <li>Routine automated testing is headless-first: hidden/offscreen B580 rendering, direct OpenGL framebuffer capture when visual validation is needed, no visible Minecraft windows, no simulated input and no foreground-focus dependency. Visible-window fallback requires approval.</li>
        <li>No competing GPU benchmarks or duplicate game processes.</li>
      </ul>
    </div>
    <div>
      <h3>Metric definitions</h3>
      <ul class="clean small">
        <li><strong>Mean FPS:</strong> <code>1000 * N / sum(frame_interval_ms)</code> over measured frames.</li>
        <li><strong>1% / 0.1% lows:</strong> sort frame intervals ascending; take the mean of the slowest 1% / 0.1% frames (count <code>max(1, ceil(p * N))</code>) and report the reciprocal as FPS. Final rounding is locked with the analysis script.</li>
        <li><strong>Frametime percentiles:</strong> p50, p95, p99, p99.9 of measured frame intervals in milliseconds.</li>
        <li><strong>Decisions:</strong> <span class="badge badge-green">KEEP</span> keep the change, <span class="badge badge-red">REVERT</span> revert it, <span class="badge badge-amber">INVESTIGATE</span> needs more evidence. Regressions stay disabled.</li>
        <li><strong>Missing values:</strong> reported as pending/dash, never as zero or an estimate.</li>
      </ul>
    </div>
  </div>
</section>"""

    limitations_section = """
<section id="limitations" class="panel" aria-labelledby="limitations-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Scope and caveats</div>
      <h2 id="limitations-title">Limitations</h2>
    </div>
  </div>
  <ul class="clean">
    <li><strong>Sanitized summaries only:</strong> this dashboard renders summary JSON and optional metadata; raw CSVs, logs, screenshots and crash dumps stay local under <code>reports/local/</code>.</li>
    <li><strong>Verified platform:</strong> Intel Arc B580 12 GB, driver 32.0.101.8991, Windows 11 build 26300. Other GPUs, drivers and Windows builds require their own validation; workaround allowlists are driver-specific.</li>
    <li><strong>Pending measurements:</strong> reproducible baseline suite (five clean runs, scenarios A-L), native delayed timer-query microbenchmark matrix, PresentMon/ETW integration and valid in-game Voxy terrain A/B are not measured yet.</li>
    <li><strong>Headless-first gate pending:</strong> hidden-window Minecraft + Voxy rendering on the real B580, programmatic world loading/camera control, direct OpenGL framebuffer capture, GPU timer queries and structured telemetry must be demonstrated before further optimization work; visible-window fallback is not used without approval.</li>
    <li><strong>Toolchain:</strong> local native builds currently use MinGW GCC diagnostic-only because MSVC Build Tools and the Windows SDK are absent; cloud CI cannot prove B580 behavior.</li>
    <li><strong>Third-party software:</strong> Voxy is all-rights-reserved and is never copied, vendored or redistributed; no Voxy source or JAR is embedded here.</li>
    <li><strong>Unavailable telemetry:</strong> ReBAR and PCIe link state were not reliably detectable; unavailable metrics are recorded as null/pending, never fabricated.</li>
  </ul>
</section>"""

    settings_section = """
<section id="settings" class="panel" aria-labelledby="settings-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Configuration</div>
      <h2 id="settings-title">Recommended settings</h2>
    </div>
    <span class="small muted">Unverified flags stay off by default</span>
  </div>
  <div class="table-scroll">
    <table class="config-table">
      <thead><tr><th scope="col">Key</th><th scope="col">Default</th><th scope="col">Guidance</th></tr></thead>
      <tbody>
        <tr><td><code>safe_mode</code></td><td><code>0</code></td><td>Set to <code>1</code> (or <code>ARCGL_SAFE_MODE=1</code>) for pass-through safe mode: every resolved pointer is the genuine driver pointer.</td></tr>
        <tr><td><code>framebuffer_clear_workaround</code></td><td><code>auto</code></td><td>Narrow DSA depth-clear fallback only when the verified Intel B580 / driver profile matches. Off otherwise.</td></tr>
        <tr><td><code>profiling</code></td><td><code>0</code></td><td>Opt-in buffered counters/timing for diagnostics; keep off for clean performance runs and measure overhead before enabling.</td></tr>
        <tr><td><code>state_cache</code></td><td><code>0</code></td><td>Experimental; only after equivalence tests prove skipped calls are safe.</td></tr>
        <tr><td><code>indirect_draw_workaround</code></td><td><code>0</code></td><td>Disabled until native benchmarks and semantics-equivalence checks justify a change.</td></tr>
        <tr><td><code>shader_cache</code></td><td><code>0</code></td><td>Experimental program-binary cache research; preserve user caches and semantics.</td></tr>
        <tr><td><code>experimental</code></td><td><code>0</code></td><td>Never enabled by default.</td></tr>
        <tr><td><code>profile</code></td><td><code>auto</code></td><td>Selects the verified hardware/driver profile; unknown configurations fail open.</td></tr>
      </tbody>
    </table>
  </div>
  <p class="small muted">Restart the game after changing <code>arcgl.cfg</code> or <code>ARCGL_*</code> environment overrides. Disable frame caps and VSync only in the dedicated benchmark profile. The original <code>Everything Voxy</code> instance includes a dynamic-FPS mod and must remain untouched; validate in the isolated <code>ArcGL Lab</code> instance.</p>
</section>"""

    rollback_section = """
<section id="rollback" class="panel" aria-labelledby="rollback-title">
  <div class="panel-head">
    <div>
      <div class="eyebrow">Reversible by design</div>
      <h2 id="rollback-title">Rollback</h2>
    </div>
  </div>
  <ol class="clean">
    <li><strong>Instant disable:</strong> set <code>safe_mode=1</code> in <code>arcgl.cfg</code> or <code>ARCGL_SAFE_MODE=1</code> and restart; all wrappers are bypassed.</li>
    <li><strong>Remove interception:</strong> delete the <code>-Dorg.lwjgl.opengl.libname=...</code> JVM argument from the isolated <code>ArcGL Lab</code> <code>instance.cfg</code> and restart; LWJGL loads the default driver again.</li>
    <li><strong>Scripted rollback:</strong> run <code>powershell -ExecutionPolicy Bypass -File scripts/uninstall-test.ps1</code> to restore backed-up isolated instance config and remove ArcGL files from the sandbox (verify the active lab path before use).</li>
    <li><strong>Isolation guarantee:</strong> original Prism Launcher data and original instances are untouched; no system DLLs, drivers, registry keys or user-wide installations are modified.</li>
  </ol>
</section>"""

    disclaimer = (
        "ArcGL is an independent compatibility and optimization project. "
        "It is not affiliated with, endorsed by, or an official driver from Intel."
    )

    experiments_field = experiments_label or "none"
    toc = (
        '<nav class="toc" aria-label="Dashboard sections">'
        '<a href="#benchmarks">Benchmarks</a>'
        '<a href="#defects">Confirmed defect</a>'
        '<a href="#hypotheses">Hypotheses</a>'
        '<a href="#experiments">Experiments</a>'
        '<a href="#architecture">Architecture</a>'
        '<a href="#methodology">Methodology</a>'
        '<a href="#limitations">Limitations</a>'
        '<a href="#settings">Recommended settings</a>'
        '<a href="#rollback">Rollback</a>'
        "</nav>"
    )

    return f"""<!DOCTYPE html>
<html lang="en">
<head>
<meta charset="utf-8">
<meta name="viewport" content="width=device-width, initial-scale=1">
<meta name="generator" content="ArcGL tools/generate_dashboard.py">
<meta name="description" content="ArcGL local performance dashboard generated from sanitized benchmark summaries. No external assets.">
<title>{esc(clean_title)}</title>
<style>{CSS}</style>
</head>
<body>
<a class="skip-link" href="#main">Skip to content</a>
<header class="hero">
  <div class="wrap">
    <div class="hero-top">
      <div>
        <div class="brand">
          <div class="brand-mark" aria-hidden="true">AG</div>
          <div>
            <div class="eyebrow">ArcGL &middot; Native OpenGL compatibility &amp; optimization</div>
            <h1>{esc(shown_meta)}</h1>
          </div>
        </div>
        <p class="subtitle">Local static dashboard. Every value below comes from sanitized summary JSON or human-verified experiment metadata; missing data is shown as pending, never estimated.</p>
      </div>
    </div>
    <div class="meta-row">
      <span class="pill"><strong>Generated</strong> {esc(generated_at)}</span>
      <span class="pill"><strong>Summary files</strong> {summary_file_count}</span>
      <span class="pill"><strong>Runs</strong> {len(runs)}</span>
      <span class="pill"><strong>JSON scanned</strong> {json_files_scanned}</span>
      <span class="pill"><strong>Experiments</strong> {len(experiments)}</span>
      <span class="pill"><strong>Defect metadata</strong> {'metadata JSON' if metadata['defects_from_metadata'] else 'embedded default'}</span>
    </div>
    {toc}
  </div>
</header>
<main id="main">
  <div class="wrap">
    {''.join(banners)}
    <section id="overview" class="panel" aria-labelledby="overview-title">
      <div class="panel-head">
        <div>
          <div class="eyebrow">At a glance</div>
          <h2 id="overview-title">Summary</h2>
        </div>
        <span class="small muted">Only reported values are aggregated</span>
      </div>
      {build_cards(runs, summary_file_count)}
    </section>
    {benchmarks_section}
    {defects_section}
    {hypotheses_section}
    {experiments_section}
    {architecture_section}
    {methodology_section}
    {limitations_section}
    {settings_section}
    {rollback_section}
  </div>
</main>
<footer>
  <div class="wrap">
    <p>{esc(disclaimer)}</p>
    <p>Generated locally by <code>tools/generate_dashboard.py</code> from sanitized data. Experiment source: <code>{esc(experiments_field)}</code>. Self-contained HTML with inline CSS/JS; no CDNs or external assets.</p>
    <p>Regenerate: <code>python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html</code></p>
  </div>
</footer>
<script type="application/json" id="arcgl-data">{build_payload(runs, clean_title)}</script>
<script>{JS}</script>
</body>
</html>
"""


# ---------------------------------------------------------------------------
# CLI
# ---------------------------------------------------------------------------


def parse_args(argv: list[str] | None = None) -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description=(
            "Generate the self-contained ArcGL HTML dashboard from sanitized benchmark "
            "summary JSON files and optional EXPERIMENTS.md / metadata JSON."
        ),
        formatter_class=argparse.RawDescriptionHelpFormatter,
        epilog=(
            "Examples:\n"
            "  python tools/generate_dashboard.py --input reports/benchmarks --output reports/local/dashboard.html\n"
            "  python tools/generate_dashboard.py --input reports/local/dashboard_fixture --output reports/local/dashboard_fixture/dashboard.html --title \"ArcGL Fixture Dashboard\"\n"
            "  python tools/generate_dashboard.py --input reports/benchmarks --experiments EXPERIMENTS.md --output reports/local/dashboard.html\n"
        ),
    )
    parser.add_argument(
        "--input",
        "-i",
        action="append",
        nargs="+",
        metavar="PATH",
        help=(
            "Input directory or JSON/Markdown file(s); repeatable. Directories are scanned "
            "recursively for .json summaries/metadata and EXPERIMENTS.md. Default: reports/benchmarks."
        ),
    )
    parser.add_argument(
        "--output",
        "-o",
        required=True,
        metavar="HTML",
        help="Output HTML path (parent directories are created).",
    )
    parser.add_argument(
        "--title",
        default="ArcGL Performance Dashboard",
        help="Dashboard title (default: ArcGL Performance Dashboard).",
    )
    parser.add_argument(
        "--experiments",
        metavar="MD",
        help="Explicit EXPERIMENTS.md file; overrides experiment files discovered in inputs.",
    )
    parser.add_argument(
        "--metadata",
        metavar="JSON",
        help="Explicit dashboard metadata JSON; overrides metadata discovered in inputs.",
    )
    return parser.parse_args(argv)


def main(argv: list[str] | None = None) -> int:
    args = parse_args(argv)
    raw_inputs = [item for group in (args.input or []) for item in group]
    if not raw_inputs:
        raw_inputs = [str(DEFAULT_INPUT)]

    try:
        loaded = load_inputs(raw_inputs, args.experiments, args.metadata)
    except InputError as exc:
        print(f"error: {sanitize_text(str(exc))}", file=sys.stderr)
        return 2

    title = clean_line(args.title) or "ArcGL Performance Dashboard"
    generated_at = datetime.now(timezone.utc).strftime("%Y-%m-%d %H:%M UTC")

    output_path = Path(args.output)
    try:
        output_path.parent.mkdir(parents=True, exist_ok=True)
        html_text = render_html(
            title=title,
            runs=loaded["runs"],
            experiments=loaded["experiments"],
            experiments_label=loaded["experiments_label"],
            metadata=loaded["metadata"],
            summary_file_count=len(loaded["summary_files"]),
            json_files_scanned=loaded["json_files_scanned"],
            generated_at=generated_at,
            warnings=loaded["warnings"],
        )
        output_path.write_text(html_text, encoding="utf-8", newline="\n")
    except OSError as exc:
        print(f"error: cannot write {display_path(output_path)}: {exc.strerror or exc}", file=sys.stderr)
        return 2

    for warning in loaded["warnings"]:
        print(f"warning: {warning}", file=sys.stderr)

    print(f"Dashboard written: {display_path(output_path)}")
    print(
        "Summary: "
        f"runs={len(loaded['runs'])}, summary_files={len(loaded['summary_files'])}, "
        f"json_scanned={loaded['json_files_scanned']}, experiments={len(loaded['experiments'])}, "
        f"warnings={len(loaded['warnings'])}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
