#!/usr/bin/env python3
"""ArcGL Diagnostics loopback HTTP client and CLI (standard library only).

Talks to the client-only Fabric mod ``arcgl-diagnostics`` running inside the
isolated Minecraft instance. The server listens on 127.0.0.1 only and requires
``Authorization: Bearer <token>`` on every request. The token is read from a
token file, the environment, or the session file written by the mod; it is
never printed, logged or included in error messages.

Exit codes:
    0  success
    2  HTTP/API error (non-2xx, ``ok:false``, failed/stopped/timed-out wait)
    3  connection failure (refused, reset, timeout)
    4  invalid arguments or local configuration (missing session/token, bad host)
"""
from __future__ import annotations

import argparse
import http.client
import ipaddress
import json
import math
import os
import re
import shutil
import sys
import time
import urllib.error
import urllib.parse
import urllib.request
from pathlib import Path, PurePosixPath, PureWindowsPath
from typing import Any

VERSION = "0.1.0"

EXIT_OK = 0
EXIT_API = 2
EXIT_CONNECTION = 3
EXIT_USAGE = 4

DEFAULT_HOST = "127.0.0.1"
DEFAULT_PORT = 8765
DEFAULT_TIMEOUT_S = 10.0
MAX_TIMEOUT_S = 3600.0
DEFAULT_WAIT_TIMEOUT_S = 300.0
DEFAULT_POLL_INTERVAL_S = 0.25
MAX_RESPONSE_BYTES = 16 * 1024 * 1024

SESSION_SCHEMA = "arcgl.diagnostics.session.v1"
SESSION_FILE_NAME = "arcgl-diagnostics-session.json"

ENV_SESSION = "ARCGL_DIAG_SESSION"
ENV_TOKEN = "ARCGL_DIAG_TOKEN"
ENV_PORT = "ARCGL_DIAG_PORT"
ENV_GAME_DIR = "ARCGL_DIAG_GAME_DIR"

TERMINAL_JOB_STATES = frozenset({"completed", "stopped", "failed"})
WEATHER_CHOICES = ("clear", "rain", "thunder")
CAMERA_FIELDS = ("x", "y", "z", "yaw", "pitch")
SCENARIO_RE = re.compile(r"^[a-z0-9_]{1,40}$")
JOB_ID_RE = re.compile(r"^[A-Za-z0-9_-]{1,80}$")


class CliError(Exception):
    """Error with a stable process exit code and optional API payload."""

    def __init__(
        self,
        message: str,
        *,
        exit_code: int = EXIT_API,
        code: str | None = None,
        status: int | None = None,
        payload: Any = None,
        details: Any = None,
    ) -> None:
        super().__init__(message)
        self.message = message
        self.exit_code = exit_code
        self.code = code
        self.status = status
        self.payload = payload
        self.details = details

    def format(self) -> str:
        prefix = f"HTTP {self.status}: " if self.status is not None and not self.message.startswith("HTTP ") else ""
        suffix = f" (code={self.code})" if self.code else ""
        return f"error: {prefix}{self.message}{suffix}"


class _ArgumentParser(argparse.ArgumentParser):
    """ArgumentParser that reports usage errors with exit code 4 (not 2)."""

    def error(self, message: str) -> None:  # type: ignore[override]
        self.print_usage(sys.stderr)
        self.exit(EXIT_USAGE, f"{self.prog}: error: {message}\n")


class _NoRedirect(urllib.request.HTTPRedirectHandler):
    """Refuse redirects so the Authorization header never leaves loopback."""

    def redirect_request(self, req, fp, code, msg, headers, newurl):  # type: ignore[override]
        return None


# ---------------------------------------------------------------------------
# Local configuration resolution
# ---------------------------------------------------------------------------


def _read_json_file(path: Path, what: str) -> Any:
    try:
        text = path.read_text(encoding="utf-8")
    except FileNotFoundError:
        raise CliError(f"{what} not found: {path}", exit_code=EXIT_USAGE) from None
    except OSError as exc:
        raise CliError(f"cannot read {what} {path}: {exc.strerror or exc}", exit_code=EXIT_USAGE) from None
    try:
        return json.loads(text)
    except json.JSONDecodeError as exc:
        raise CliError(f"{what} {path} is not valid JSON: {exc}", exit_code=EXIT_USAGE) from None


def load_session(path: Path, *, required: bool) -> dict[str, Any] | None:
    if not path.exists():
        if required:
            raise CliError(
                f"session file not found: {path} (start Minecraft with arcgl-diagnostics or pass --port/--token-file)",
                exit_code=EXIT_USAGE,
            )
        return None
    data = _read_json_file(path, "session file")
    if not isinstance(data, dict):
        raise CliError(f"session file {path} must contain a JSON object", exit_code=EXIT_USAGE)
    schema = data.get("schema")
    if schema is not None and schema != SESSION_SCHEMA:
        raise CliError(
            f"unsupported session schema {schema!r} in {path} (expected {SESSION_SCHEMA!r})",
            exit_code=EXIT_USAGE,
        )
    return data


def resolve_host(raw_host: str) -> str:
    host = (raw_host or "").strip()
    if not host:
        raise CliError("--host must not be empty", exit_code=EXIT_USAGE)
    if host.lower() == "localhost":
        return "127.0.0.1"
    try:
        ip = ipaddress.ip_address(host)
    except ValueError:
        raise CliError(
            f"refusing non-loopback host {raw_host!r}: the diagnostics server only accepts 127.0.0.1, ::1 or localhost",
            exit_code=EXIT_USAGE,
        ) from None
    if not ip.is_loopback:
        raise CliError(
            f"refusing non-loopback host {raw_host!r}: the diagnostics server only accepts 127.0.0.1, ::1 or localhost",
            exit_code=EXIT_USAGE,
        )
    return str(ip)


def _parse_port(value: Any, source: str) -> int:
    try:
        if isinstance(value, bool):
            raise ValueError
        port = int(str(value).strip())
    except (TypeError, ValueError):
        raise CliError(f"invalid port from {source}: {value!r}", exit_code=EXIT_USAGE) from None
    if not 1 <= port <= 65535:
        raise CliError(f"port from {source} out of range 1..65535: {port}", exit_code=EXIT_USAGE)
    return port


def _validate_timeout(value: float, name: str) -> float:
    if not isinstance(value, (int, float)) or not math.isfinite(value) or value <= 0 or value > MAX_TIMEOUT_S:
        raise CliError(f"{name} must be a finite number in (0, {int(MAX_TIMEOUT_S)}]", exit_code=EXIT_USAGE)
    return float(value)


def resolve_token(args: argparse.Namespace, session: dict[str, Any] | None) -> str:
    if args.token_file:
        path = Path(args.token_file)
        try:
            raw = path.read_text(encoding="utf-8")
        except FileNotFoundError:
            raise CliError(f"token file not found: {path}", exit_code=EXIT_USAGE) from None
        except OSError as exc:
            raise CliError(f"cannot read token file {path}: {exc.strerror or exc}", exit_code=EXIT_USAGE) from None
        token = raw.strip()
        if not token:
            raise CliError(f"token file {path} is empty", exit_code=EXIT_USAGE)
        if any(ch.isspace() for ch in token):
            raise CliError(f"token file {path} must contain a single token without whitespace", exit_code=EXIT_USAGE)
        return token

    env_token = (os.environ.get(ENV_TOKEN) or "").strip()
    if env_token:
        return env_token

    if session is not None:
        session_token = session.get("token")
        if isinstance(session_token, str) and session_token.strip():
            return session_token.strip()

    raise CliError(
        f"no bearer token available: pass --token-file, set {ENV_TOKEN}, or point --session at {SESSION_FILE_NAME}",
        exit_code=EXIT_USAGE,
    )


def resolve_session_path(args: argparse.Namespace, game_dir: Path | None) -> tuple[Path, bool]:
    """Return (session path, explicitly_requested)."""
    if args.session:
        return Path(args.session), True
    env_session = (os.environ.get(ENV_SESSION) or "").strip()
    if env_session:
        return Path(env_session), False
    if game_dir is not None:
        return game_dir / SESSION_FILE_NAME, False
    return Path.cwd() / SESSION_FILE_NAME, False


# ---------------------------------------------------------------------------
# HTTP client
# ---------------------------------------------------------------------------


def _parse_error_payload(raw: bytes, status: int, reason: str) -> tuple[str, Any, Any, Any]:
    """Extract (message, code, details, payload) from a non-2xx body."""
    text = raw.decode("utf-8", errors="replace").strip()
    payload: Any = None
    if text:
        try:
            payload = json.loads(text)
        except json.JSONDecodeError:
            payload = None
    code: str | None = None
    details: Any = None
    message: str | None = None
    if isinstance(payload, dict):
        err = payload.get("error")
        if isinstance(err, dict):
            if isinstance(err.get("code"), str) and err["code"]:
                code = err["code"]
            if isinstance(err.get("message"), str) and err["message"]:
                message = err["message"]
            details = err.get("details")
        elif isinstance(err, str) and err:
            message = err
        if message is None and isinstance(payload.get("message"), str) and payload["message"]:
            message = payload["message"]
        if code is None and isinstance(payload.get("code"), str) and payload["code"]:
            code = payload["code"]
    if message is None:
        if text:
            message = text[:300] + ("..." if len(text) > 300 else "")
        else:
            message = reason or "request failed"
    return message, code, details, payload


class DiagClient:
    """Minimal authenticated JSON client for the loopback diagnostics API."""

    def __init__(self, host: str, port: int, token: str, timeout: float) -> None:
        self.host = host
        self.port = port
        self._token = token
        self.timeout = timeout
        self._netloc = f"[{host}]:{port}" if ":" in host else f"{host}:{port}"
        # Empty ProxyHandler: never route loopback traffic through a system proxy.
        self._opener = urllib.request.build_opener(urllib.request.ProxyHandler({}), _NoRedirect())

    def __repr__(self) -> str:  # never expose the token
        return f"DiagClient(host={self.host!r}, port={self.port}, timeout={self.timeout!r})"

    def _read_bounded(self, stream, what: str) -> bytes:
        try:
            data = stream.read(MAX_RESPONSE_BYTES + 1)
        except (OSError, http.client.HTTPException) as exc:
            raise CliError(f"connection lost while reading {what}: {exc}", exit_code=EXIT_CONNECTION) from None
        if len(data) > MAX_RESPONSE_BYTES:
            raise CliError(
                f"{what} exceeded the {MAX_RESPONSE_BYTES} byte client limit",
                exit_code=EXIT_API,
                code="response_too_large",
            )
        return data

    def get(self, path: str, *, timeout: float | None = None) -> dict[str, Any]:
        return self.request("GET", path, None, timeout=timeout)

    def post(self, path: str, payload: dict[str, Any] | None = None, *, timeout: float | None = None) -> dict[str, Any]:
        return self.request("POST", path, payload if payload is not None else {}, timeout=timeout)

    def request(
        self,
        method: str,
        path: str,
        payload: dict[str, Any] | None = None,
        *,
        timeout: float | None = None,
    ) -> dict[str, Any]:
        url = f"http://{self._netloc}{path}"
        data: bytes | None = None
        headers = {
            "Authorization": f"Bearer {self._token}",
            "Accept": "application/json",
            "User-Agent": f"arcgl-diag/{VERSION}",
            "Connection": "close",
        }
        if payload is not None:
            try:
                data = json.dumps(payload, separators=(",", ":"), allow_nan=False).encode("utf-8")
            except (TypeError, ValueError) as exc:
                raise CliError(f"request payload is not valid JSON: {exc}", exit_code=EXIT_USAGE) from None
            headers["Content-Type"] = "application/json"
        req = urllib.request.Request(url, data=data, headers=headers, method=method)
        effective_timeout = self.timeout if timeout is None else timeout
        try:
            with self._opener.open(req, timeout=effective_timeout) as resp:
                status = resp.status
                reason = resp.reason or ""
                raw = self._read_bounded(resp, "response")
        except urllib.error.HTTPError as exc:
            status = exc.code
            reason = exc.reason or ""
            try:
                raw = self._read_bounded(exc, "error response")
            finally:
                exc.close()
            message, code, details, err_payload = _parse_error_payload(raw, status, reason)
            raise CliError(
                f"HTTP {status} {reason}: {message}".strip(),
                exit_code=EXIT_API,
                code=code,
                status=status,
                payload=err_payload,
                details=details,
            ) from None
        except (urllib.error.URLError, TimeoutError, OSError, http.client.HTTPException) as exc:
            reason = getattr(exc, "reason", exc)
            if isinstance(reason, TimeoutError) or "timed out" in str(reason).lower():
                detail = f"request to {self._netloc}{path} timed out after {effective_timeout:g}s"
            else:
                detail = f"cannot reach ArcGL Diagnostics at {self._netloc}{path}: {reason}"
            raise CliError(detail, exit_code=EXIT_CONNECTION, code="connection_failed") from None

        if not (200 <= status < 300):
            # Defensive: opener normally raises HTTPError for non-2xx statuses.
            message, code, details, err_payload = _parse_error_payload(raw, status, reason)
            raise CliError(
                f"HTTP {status} {reason}: {message}".strip(),
                exit_code=EXIT_API,
                code=code,
                status=status,
                payload=err_payload,
                details=details,
            )

        try:
            body = json.loads(raw.decode("utf-8"))
        except (UnicodeDecodeError, json.JSONDecodeError) as exc:
            snippet = raw[:200].decode("utf-8", errors="replace").strip()
            raise CliError(
                f"HTTP {status} response was not valid JSON: {exc}" + (f" (body starts with: {snippet!r})" if snippet else ""),
                exit_code=EXIT_API,
                code="invalid_json_response",
                status=status,
            ) from None
        if not isinstance(body, dict):
            raise CliError(
                f"HTTP {status} response must be a JSON object, got {type(body).__name__}",
                exit_code=EXIT_API,
                code="invalid_json_response",
                status=status,
            )
        if body.get("ok") is False:
            message, code, details, _ = _parse_error_payload(raw, status, reason)
            raise CliError(
                f"API reported ok=false: {message}",
                exit_code=EXIT_API,
                code=code or "api_error",
                status=status,
                payload=body,
                details=details,
            )
        return body


# ---------------------------------------------------------------------------
# Command handlers
# ---------------------------------------------------------------------------


def _require_some(names: dict[str, Any], option_hint: str) -> None:
    if all(value is None for value in names.values()):
        raise CliError(f"at least one of {option_hint} is required", exit_code=EXIT_USAGE)


def parse_options_json(raw: str | None) -> dict[str, Any] | None:
    if raw is None:
        return None
    try:
        parsed = json.loads(raw)
    except json.JSONDecodeError as exc:
        raise CliError(f"--options is not valid JSON: {exc}", exit_code=EXIT_USAGE) from None
    if not isinstance(parsed, dict):
        raise CliError("--options must be a JSON object, for example '{\"lod_distance\":32}'", exit_code=EXIT_USAGE)
    return parsed


def build_benchmark_payload(args: argparse.Namespace) -> dict[str, Any]:
    scenario = args.scenario
    if not isinstance(scenario, str) or not SCENARIO_RE.match(scenario):
        raise CliError(
            "--scenario must match [a-z0-9_]{1,40} (for example static_terrain)",
            exit_code=EXIT_USAGE,
        )
    if args.duration_ms is None or args.duration_ms <= 0:
        raise CliError("--duration-ms must be a positive integer", exit_code=EXIT_USAGE)
    if args.warmup_ms is None or args.warmup_ms < 0:
        raise CliError("--warmup-ms must be a non-negative integer", exit_code=EXIT_USAGE)
    payload: dict[str, Any] = {
        "scenario": scenario,
        "duration_ms": int(args.duration_ms),
        "warmup_ms": int(args.warmup_ms),
    }
    options = parse_options_json(args.options)
    if options is not None:
        payload["options"] = options
    return payload


def build_camera_payload(args: argparse.Namespace) -> dict[str, Any]:
    payload: dict[str, Any] = {}
    for field in CAMERA_FIELDS:
        value = getattr(args, field)
        if value is None:
            continue
        if not math.isfinite(value):
            raise CliError(f"--{field} must be a finite number", exit_code=EXIT_USAGE)
        payload[field] = float(value)
    _require_some(payload, "--x, --y, --z, --yaw or --pitch")
    return payload


def build_world_state_payload(args: argparse.Namespace) -> dict[str, Any]:
    payload: dict[str, Any] = {}
    if args.time is not None:
        value = args.time.strip()
        if not value:
            raise CliError("--time must not be empty (for example day, noon, 18000)", exit_code=EXIT_USAGE)
        payload["time_of_day"] = value
    if args.weather is not None:
        if args.weather not in WEATHER_CHOICES:
            raise CliError(f"--weather must be one of {', '.join(WEATHER_CHOICES)}", exit_code=EXIT_USAGE)
        payload["weather"] = args.weather
    _require_some(payload, "--time or --weather")
    return payload


def validate_job_id(job_id: str) -> str:
    if not isinstance(job_id, str) or not JOB_ID_RE.match(job_id):
        raise CliError("job id must match [A-Za-z0-9_-]{1,80}", exit_code=EXIT_USAGE)
    return job_id


def validate_job_response(payload: dict[str, Any], job_id: str) -> dict[str, Any]:
    """Return the job object from a GET /jobs/{id} response (flat or nested)."""
    job = payload.get("job")
    if isinstance(job, dict):
        return job
    return payload


def job_state(job: dict[str, Any]) -> str | None:
    state = job.get("state")
    return state if isinstance(state, str) else None


def validate_relative_file(file_value: Any, what: str = "screenshot") -> str:
    """Validate a game-dir-relative path returned by the server before copying."""
    if not isinstance(file_value, str) or not file_value.strip():
        raise CliError(
            f"server response did not include a relative 'file' path for {what}",
            exit_code=EXIT_API,
            code="invalid_capture_path" if what != "screenshot" else "invalid_screenshot_path",
        )
    rel = file_value.strip()
    if "\x00" in rel:
        raise CliError("invalid screenshot path in response: contains NUL", exit_code=EXIT_API, code="invalid_screenshot_path")
    # Reject absolute paths, drive letters, UNC paths and parent traversal in either separator style.
    posix = PurePosixPath(rel)
    win = PureWindowsPath(rel)
    if posix.is_absolute() or win.is_absolute() or win.drive or win.root:
        raise CliError(
            f"invalid {what} path in response (absolute): {rel!r}",
            exit_code=EXIT_API,
            code="invalid_capture_path" if what != "screenshot" else "invalid_screenshot_path",
        )
    parts = [p for p in re.split(r"[\\/]+", rel) if p not in ("", ".")]
    if not parts or any(p == ".." for p in parts):
        raise CliError(
            f"invalid {what} path in response: {rel!r}",
            exit_code=EXIT_API,
            code="invalid_capture_path" if what != "screenshot" else "invalid_screenshot_path",
        )
    return "/".join(parts)


def copy_game_file(game_dir: Path, rel_file: str, out_path: Path, *, what: str = "screenshot") -> None:
    """Copy a server-provided game-dir-relative file to out_path without allowing traversal."""
    prefix = "invalid_capture_path" if what != "screenshot" else "invalid_screenshot_path"
    missing_code = "capture_not_found" if what != "screenshot" else "screenshot_not_found"
    copy_code = "capture_copy_failed" if what != "screenshot" else "screenshot_copy_failed"
    try:
        resolved_game_dir = game_dir.resolve()
    except OSError as exc:
        raise CliError(f"cannot resolve game directory {game_dir}: {exc}", exit_code=EXIT_USAGE) from None
    source = (resolved_game_dir / rel_file).resolve()
    if not source.is_relative_to(resolved_game_dir):
        raise CliError(f"{what} path escapes game directory: {rel_file!r}", exit_code=EXIT_API, code=prefix)
    if not source.is_file():
        raise CliError(
            f"{what} file not found under game directory: {source} (is --game-dir / session game_dir correct?)",
            exit_code=EXIT_API,
            code=missing_code,
        )
    try:
        out_path.parent.mkdir(parents=True, exist_ok=True)
        shutil.copyfile(source, out_path)
    except OSError as exc:
        raise CliError(f"cannot copy {what} to {out_path}: {exc}", exit_code=EXIT_API, code=copy_code) from None


def screenshot_game_dir(args: argparse.Namespace, session: dict[str, Any] | None) -> Path | None:
    if args.game_dir:
        return Path(args.game_dir)
    env_game_dir = (os.environ.get(ENV_GAME_DIR) or "").strip()
    if env_game_dir:
        return Path(env_game_dir)
    if session is not None:
        gd = session.get("game_dir")
        if isinstance(gd, str) and gd.strip():
            return Path(gd)
    return None


def wait_for_job(
    client: DiagClient,
    job_id: str,
    *,
    wait_timeout: float,
    poll_interval: float,
) -> tuple[dict[str, Any], int]:
    """Poll GET /jobs/{id} until a terminal state or timeout."""
    deadline = time.monotonic() + wait_timeout
    last_payload: dict[str, Any] | None = None
    while True:
        remaining = deadline - time.monotonic()
        request_timeout = max(0.5, min(client.timeout, remaining if remaining > 0 else 0.5))
        payload = client.get(f"/jobs/{urllib.parse.quote(job_id, safe='')}", timeout=request_timeout)
        last_payload = payload
        job = validate_job_response(payload, job_id)
        state = job_state(job)
        if state in TERMINAL_JOB_STATES:
            if state == "completed":
                return payload, EXIT_OK
            error = job.get("error")
            detail = f": {error}" if error else ""
            sys.stderr.write(f"arcgl_diag: benchmark {job_id} ended with state={state}{detail}\n")
            return payload, EXIT_API
        remaining = deadline - time.monotonic()
        if remaining <= 0:
            sys.stderr.write(
                f"arcgl_diag: timed out after {wait_timeout:g}s waiting for benchmark {job_id} "
                f"(last state={state or 'unknown'})\n"
            )
            return payload, EXIT_API
        time.sleep(min(poll_interval, remaining))


# ---------------------------------------------------------------------------
# Argument parser
# ---------------------------------------------------------------------------


def _add_benchmark_start_args(p: argparse.ArgumentParser, *, include_wait: bool) -> None:
    p.add_argument("--scenario", required=True, metavar="NAME", help="scenario name, e.g. static_terrain (see docs/minecraft-diagnostics.md)")
    p.add_argument("--duration-ms", required=True, type=int, metavar="MS", help="measurement duration in milliseconds (server bounds: 500..3600000)")
    p.add_argument("--warmup-ms", required=True, type=int, metavar="MS", help="warmup duration in milliseconds (server bounds: 0..600000)")
    p.add_argument("--options", default=None, metavar="JSON", help="scenario options as a JSON object, e.g. '{\"lod_distance\":32}'")
    if include_wait:
        # dest differs from the global --timeout (HTTP request timeout) so argparse defaults do not collide.
        p.add_argument("--timeout", dest="wait_timeout", type=float, default=None, metavar="SECONDS", help="total wait budget (default: warmup + duration + 60s)")
        p.add_argument("--poll-interval", type=float, default=DEFAULT_POLL_INTERVAL_S, metavar="SECONDS", help="job poll interval (default: 0.25)")


def build_parser() -> argparse.ArgumentParser:
    epilog = """\
global options must be placed before the command, e.g.:
  arcgl_diag.py --session <gameDir>/arcgl-diagnostics-session.json status
  arcgl_diag.py --port 8765 --token-file token.txt benchmark run --scenario static_terrain --duration-ms 10000 --warmup-ms 2000
  arcgl_diag.py --json-out reports/local/run.json benchmark run --scenario rotation_360 --duration-ms 15000 --warmup-ms 3000 --options '{"degrees_per_second":90}'

exit codes: 0 ok, 2 HTTP/API error, 3 connection failure/timeout, 4 invalid arguments/config.
"""
    parser = _ArgumentParser(
        prog="arcgl_diag.py",
        description="ArcGL Diagnostics loopback HTTP client/CLI. The bearer token is never printed or logged.",
        epilog=epilog,
        formatter_class=argparse.RawDescriptionHelpFormatter,
    )
    parser.add_argument("--version", action="version", version=f"arcgl_diag.py {VERSION}")
    parser.add_argument("--host", default=DEFAULT_HOST, metavar="HOST", help="loopback host: 127.0.0.1, ::1 or localhost (default: 127.0.0.1; non-loopback rejected)")
    parser.add_argument("--port", type=int, default=None, metavar="PORT", help=f"server port (default: {ENV_PORT} env, then session file, then {DEFAULT_PORT})")
    parser.add_argument("--session", default=None, metavar="PATH", help=f"path to {SESSION_FILE_NAME} (default: {ENV_SESSION} env, --game-dir/{SESSION_FILE_NAME}, or ./{SESSION_FILE_NAME})")
    parser.add_argument("--token-file", default=None, metavar="PATH", help=f"file containing only the bearer token (overrides {ENV_TOKEN} and session token)")
    parser.add_argument("--game-dir", default=None, metavar="DIR", help=f"Minecraft game directory for screenshots and session file lookup (env: {ENV_GAME_DIR})")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT_S, metavar="SECONDS", help=f"per-request HTTP timeout (default: {DEFAULT_TIMEOUT_S:g})")
    parser.add_argument("--json-out", default=None, metavar="PATH", help="also write the final response JSON (or error payload) to PATH")

    sub = parser.add_subparsers(dest="command", required=True, metavar="<command>")

    sub.add_parser("status", help="GET /status (readiness, world, renderer summary)")
    sub.add_parser("hardware", help="GET /hardware (GL vendor/renderer/version, device, runtime)")
    sub.add_parser("metrics", help="GET /metrics (frame timing, memory, render-thread activity)")
    sub.add_parser("rendering", help="GET /rendering (settings, camera, world, frame counters)")
    sub.add_parser("voxy", help="GET /voxy (read-only Voxy inspection; unavailable values are null+reason)")
    sub.add_parser("errors", help="GET /errors (recorded mod errors and GL debug messages)")

    p_job = sub.add_parser("job", help="GET /jobs/{id}")
    p_job.add_argument("id", metavar="ID", help="benchmark id, e.g. bench_0123456789abcdef")

    p_camera = sub.add_parser("camera", help="POST /camera/set (only supplied fields change)")
    p_camera.add_argument("--x", type=float, default=None, metavar="BLOCK")
    p_camera.add_argument("--y", type=float, default=None, metavar="BLOCK")
    p_camera.add_argument("--z", type=float, default=None, metavar="BLOCK")
    p_camera.add_argument("--yaw", type=float, default=None, metavar="DEG")
    p_camera.add_argument("--pitch", type=float, default=None, metavar="DEG")

    p_world_state = sub.add_parser("world-state", help="POST /world/state (time/weather via integrated server)")
    p_world_state.add_argument("--time", default=None, metavar="VALUE", help="value for /time set, e.g. day, noon, 18000")
    p_world_state.add_argument("--weather", default=None, choices=WEATHER_CHOICES, metavar="WEATHER", help="clear, rain or thunder")

    p_world_load = sub.add_parser("world-load", help="POST /world/load (open a single-player world from the title screen)")
    p_world_load.add_argument("id", metavar="WORLD_ID", help="saves/<world_id> directory name (letters, digits, space _ ( ) . -)")

    p_shot = sub.add_parser("screenshot", help="POST /screenshot and optionally copy the PNG from --game-dir")
    p_shot.add_argument("--name", default=None, metavar="NAME", help="optional requested name (informational; vanilla chooses the file name)")
    p_shot.add_argument("--out", default=None, metavar="FILE", help="copy screenshots/<file>.png from the game directory to FILE")

    p_cap = sub.add_parser("capture", help="POST /framebuffer/capture (debug-only main RenderTarget PNG via OpenGL texture copy)")
    p_cap.add_argument("--name", default=None, metavar="NAME", help="capture base name (server sanitizes; default capture_<epoch_ms>)")
    p_cap.add_argument("--depth", action="store_true", help="send include_depth=true (default-depth readback is not enabled in this slice; response depth.captured=false with note; use voxy-depth for Voxy depth bounds)")
    p_cap.add_argument("--out", default=None, metavar="FILE", help="copy the PNG from <gameDir>/arcgl-captures to FILE")

    sub.add_parser("voxy-depth", help="GET /voxy/depth (Voxy depthBoundingBuffer readback status; currently disabled for driver safety and returns available=false with reason)")

    p_bench = sub.add_parser("benchmark", help="benchmark start / wait / run")
    bench_sub = p_bench.add_subparsers(dest="benchmark_command", required=True, metavar="<action>")

    p_start = bench_sub.add_parser("start", help="POST /benchmark/start and print {benchmark_id, state}")
    _add_benchmark_start_args(p_start, include_wait=False)

    p_wait = bench_sub.add_parser("wait", help="poll GET /jobs/{id} until completed/stopped/failed")
    p_wait.add_argument("id", metavar="ID", help="benchmark id")
    p_wait.add_argument("--timeout", dest="wait_timeout", type=float, default=DEFAULT_WAIT_TIMEOUT_S, metavar="SECONDS", help=f"total wait budget (default: {DEFAULT_WAIT_TIMEOUT_S:g})")
    p_wait.add_argument("--poll-interval", type=float, default=DEFAULT_POLL_INTERVAL_S, metavar="SECONDS", help="job poll interval (default: 0.25)")

    p_run = bench_sub.add_parser("run", help="start + wait; prints the final job object with result metrics")
    _add_benchmark_start_args(p_run, include_wait=True)

    sub.add_parser("stop", help="POST /benchmark/stop (stops the active benchmark)")
    sub.add_parser("quit", help="POST /game/quit (graceful Minecraft shutdown)")

    return parser


# ---------------------------------------------------------------------------
# Main
# ---------------------------------------------------------------------------


def _emit(payload: Any, json_out: str | None) -> None:
    text = json.dumps(payload, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
    sys.stdout.write(text)
    sys.stdout.flush()
    if json_out:
        write_json_out(json_out, payload)


def write_json_out(json_out: str, payload: Any) -> None:
    if payload is None:
        return
    path = Path(json_out)
    try:
        path.parent.mkdir(parents=True, exist_ok=True)
        text = json.dumps(payload, indent=2, ensure_ascii=False, allow_nan=False) + "\n"
        path.write_text(text, encoding="utf-8")
    except (OSError, ValueError) as exc:
        raise CliError(f"cannot write --json-out {path}: {exc}", exit_code=EXIT_API, code="json_out_failed") from None


def _validate_wait_args(wait_timeout: float, poll_interval: float) -> tuple[float, float]:
    wait_timeout = _validate_timeout(wait_timeout, "--timeout")
    if not isinstance(poll_interval, (int, float)) or not math.isfinite(poll_interval) or not 0.01 <= poll_interval <= 60.0:
        raise CliError("--poll-interval must be a finite number in [0.01, 60]", exit_code=EXIT_USAGE)
    return wait_timeout, float(poll_interval)


def run_cli(args: argparse.Namespace) -> int:
    # 1. Validate local configuration (no network yet).
    host = resolve_host(args.host)
    timeout = _validate_timeout(args.timeout, "--timeout")

    game_dir: Path | None = None
    if args.game_dir:
        game_dir = Path(args.game_dir)
    elif (os.environ.get(ENV_GAME_DIR) or "").strip():
        game_dir = Path(os.environ[ENV_GAME_DIR].strip())

    session_path, explicit_session = resolve_session_path(args, game_dir)
    session = load_session(session_path, required=explicit_session)

    if args.port is not None:
        port = _parse_port(args.port, "--port")
    elif (os.environ.get(ENV_PORT) or "").strip():
        port = _parse_port(os.environ[ENV_PORT], ENV_PORT)
    elif session is not None and session.get("port") is not None:
        port = _parse_port(session.get("port"), f"session file {session_path}")
    else:
        port = DEFAULT_PORT

    token = resolve_token(args, session)
    client = DiagClient(host, port, token, timeout)
    json_out: str | None = args.json_out
    cmd = args.command

    # Pre-validate all command-specific arguments before any request is sent.
    payload: dict[str, Any] | None = None
    job_id: str | None = None
    wait_timeout: float | None = None
    poll_interval = DEFAULT_POLL_INTERVAL_S
    if cmd == "job":
        validate_job_id(args.id)
    elif cmd == "camera":
        payload = build_camera_payload(args)
    elif cmd == "world-state":
        payload = build_world_state_payload(args)
    elif cmd == "world-load":
        world_id = args.id
        if not world_id or len(world_id) > 128 or any(ord(ch) < 32 for ch in world_id):
            raise CliError("world id must be a non-empty printable name (1..128 chars)", exit_code=EXIT_USAGE)
    elif cmd == "screenshot":
        if args.name is not None and (not args.name.strip() or len(args.name) > 64 or any(ord(ch) < 32 for ch in args.name)):
            raise CliError("--name must be 1..64 printable characters", exit_code=EXIT_USAGE)
        if args.out and screenshot_game_dir(args, session) is None:
            raise CliError(
                f"--out requires a game directory: pass --game-dir, set {ENV_GAME_DIR}, or use a session file containing game_dir",
                exit_code=EXIT_USAGE,
            )
    elif cmd == "capture":
        if args.name is not None and (not args.name.strip() or len(args.name) > 64 or any(ord(ch) < 32 for ch in args.name)):
            raise CliError("--name must be 1..64 printable characters", exit_code=EXIT_USAGE)
        if args.out and screenshot_game_dir(args, session) is None:
            raise CliError(
                f"--out requires a game directory: pass --game-dir, set {ENV_GAME_DIR}, or use a session file containing game_dir",
                exit_code=EXIT_USAGE,
            )
    elif cmd == "benchmark":
        bcmd = args.benchmark_command
        if bcmd in ("start", "run"):
            payload = build_benchmark_payload(args)
            if bcmd == "run":
                if args.wait_timeout is None:
                    wait_timeout = (int(payload["warmup_ms"]) + int(payload["duration_ms"])) / 1000.0 + 60.0
                else:
                    wait_timeout = args.wait_timeout
                wait_timeout, poll_interval = _validate_wait_args(wait_timeout, args.poll_interval)
        elif bcmd == "wait":
            validate_job_id(args.id)
            wait_timeout, poll_interval = _validate_wait_args(args.wait_timeout, args.poll_interval)
        # stop: no arguments

    # 2. Execute.
    if cmd in ("status", "hardware", "metrics", "rendering", "voxy", "errors"):
        response = client.get(f"/{cmd}")
        _emit(response, json_out)
        return EXIT_OK

    if cmd == "job":
        response = client.get(f"/jobs/{urllib.parse.quote(args.id, safe='')}")
        _emit(response, json_out)
        return EXIT_OK

    if cmd == "camera":
        _emit(client.post("/camera/set", payload), json_out)
        return EXIT_OK

    if cmd == "world-state":
        _emit(client.post("/world/state", payload), json_out)
        return EXIT_OK

    if cmd == "world-load":
        _emit(client.post("/world/load", {"world_id": args.id}), json_out)
        return EXIT_OK

    if cmd == "screenshot":
        body: dict[str, Any] = {}
        if args.name is not None:
            body["name"] = args.name
        response = client.post("/screenshot", body)
        if args.out:
            gd = screenshot_game_dir(args, session)
            assert gd is not None  # validated before the request
            copy_game_file(gd, validate_relative_file(response.get("file"), "screenshot"), Path(args.out), what="screenshot")
        _emit(response, json_out)
        return EXIT_OK

    if cmd == "capture":
        body = {}
        if args.name is not None:
            body["name"] = args.name
        if args.depth:
            body["include_depth"] = True
        response = client.post("/framebuffer/capture", body)
        if args.out:
            gd = screenshot_game_dir(args, session)
            assert gd is not None  # validated before the request
            copy_game_file(gd, validate_relative_file(response.get("file"), "capture"), Path(args.out), what="capture")
        _emit(response, json_out)
        return EXIT_OK

    if cmd == "voxy-depth":
        _emit(client.get("/voxy/depth"), json_out)
        return EXIT_OK

    if cmd == "benchmark":
        bcmd = args.benchmark_command
        if bcmd == "start":
            response = client.post("/benchmark/start", payload)
            _emit(response, json_out)
            return EXIT_OK
        if bcmd == "stop":
            _emit(client.post("/benchmark/stop", {}), json_out)
            return EXIT_OK
        if bcmd == "wait":
            final, code = wait_for_job(client, args.id, wait_timeout=wait_timeout or DEFAULT_WAIT_TIMEOUT_S, poll_interval=poll_interval)
            _emit(final, json_out)
            return code
        if bcmd == "run":
            assert payload is not None
            started = client.post("/benchmark/start", payload)
            started_id = started.get("benchmark_id")
            if not isinstance(started_id, str) or not JOB_ID_RE.match(started_id):
                raise CliError("server response to /benchmark/start did not include a valid benchmark_id", exit_code=EXIT_API, code="invalid_start_response", payload=started)
            try:
                final, code = wait_for_job(
                    client,
                    started_id,
                    wait_timeout=wait_timeout or DEFAULT_WAIT_TIMEOUT_S,
                    poll_interval=poll_interval,
                )
            except CliError as exc:
                if exc.payload is None and started is not None:
                    exc.payload = {"start": started}
                raise
            _emit(final, json_out)
            return code

    if cmd == "stop":
        _emit(client.post("/benchmark/stop", {}), json_out)
        return EXIT_OK

    if cmd == "quit":
        _emit(client.post("/game/quit", {}), json_out)
        return EXIT_OK

    raise CliError(f"unknown command: {cmd}", exit_code=EXIT_USAGE)


def main(argv: list[str] | None = None) -> int:
    for stream in (sys.stdout, sys.stderr):
        reconfigure = getattr(stream, "reconfigure", None)
        if callable(reconfigure):
            try:
                reconfigure(encoding="utf-8", errors="replace")
            except Exception:
                pass

    parser = build_parser()
    args = parser.parse_args(argv)
    json_out = getattr(args, "json_out", None)
    try:
        return run_cli(args)
    except CliError as exc:
        sys.stderr.write(f"arcgl_diag: {exc.format()}\n")
        if exc.payload is not None and json_out:
            try:
                write_json_out(json_out, exc.payload)
            except CliError:
                pass
        return exc.exit_code
    except BrokenPipeError:
        return EXIT_OK
    except KeyboardInterrupt:
        sys.stderr.write("arcgl_diag: interrupted\n")
        return 130


if __name__ == "__main__":
    raise SystemExit(main())
