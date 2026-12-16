#!/usr/bin/env python3
"""Headless-first ArcGL benchmark orchestration runner.

Launches the isolated Prism instance with a hidden Minecraft window (via the
ArcGL Diagnostics mod), waits for authenticated readiness, loads the benchmark
world, verifies B580 rendering, runs deterministic scenarios, captures the main
render target directly through the OpenGL/Blaze3D backend, saves raw results
locally and gracefully quits. Never prints or stores the session token.

Requires: tools/arcgl_diag.py, ArcGL Diagnostics mod in the isolated instance.
"""
from __future__ import annotations

import argparse
import ctypes
import datetime as dt
import json
import os
import shutil
import subprocess
import sys
import time
from pathlib import Path
from typing import Any

TOOLS = Path(__file__).resolve().parent
ROOT = TOOLS.parent
sys.path.insert(0, str(TOOLS))
import arcgl_diag  # type: ignore  # local stdlib-only client

SOFTWARE_MARKERS = ("gdi generic", "warp", "llvmpipe", "swiftshader", "microsoft basic render")
DEFAULT_INSTANCE = "ArcGL Lab"
DEFAULT_WORLD = "New World"


def utc_now() -> str:
    return dt.datetime.now(dt.timezone.utc).strftime("%Y-%m-%dT%H:%M:%SZ")


def default_instance_dir() -> Path:
    return Path(os.environ.get("APPDATA", "")) / "PrismLauncher" / "instances" / DEFAULT_INSTANCE


def default_prism_exe() -> Path:
    return Path(os.environ.get("LOCALAPPDATA", "")) / "Programs" / "PrismLauncher" / "prismlauncher.exe"


def git_info() -> dict[str, Any]:
    def run(args: list[str]) -> str | None:
        try:
            p = subprocess.run(args, cwd=str(ROOT), capture_output=True, text=True, timeout=10)
            return p.stdout.strip() if p.returncode == 0 else None
        except Exception:
            return None
    return {
        "commit": run(["git", "rev-parse", "HEAD"]),
        "branch": run(["git", "rev-parse", "--abbrev-ref", "HEAD"]),
        "dirty": bool(run(["git", "status", "--porcelain"])),
    }


def read_session(path: Path) -> dict[str, Any]:
    s = arcgl_diag.load_session(path, required=True)
    if not isinstance(s, dict):
        raise RuntimeError("invalid session file")
    return s


def hidden_popen(args: list[str]) -> subprocess.Popen:
    si = subprocess.STARTUPINFO()
    si.dwFlags |= subprocess.STARTF_USESHOWWINDOW
    si.wShowWindow = 0  # SW_HIDE
    flags = getattr(subprocess, "CREATE_NO_WINDOW", 0)
    return subprocess.Popen(args, startupinfo=si, creationflags=flags, cwd=str(ROOT),
                            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def make_client(session: dict[str, Any], timeout: float) -> arcgl_diag.DiagClient:
    return arcgl_diag.DiagClient("127.0.0.1", int(session["port"]), str(session["token"]), timeout)


def wait_http(client: arcgl_diag.DiagClient, timeout: float) -> dict[str, Any]:
    deadline = time.time() + timeout
    last: Any = None
    while time.time() < deadline:
        try:
            st = client.get("/status", timeout=8)
            return st
        except Exception as e:  # noqa: BLE001
            last = e
            time.sleep(2)
    raise RuntimeError(f"diagnostics HTTP did not become ready: {last}")


def wait_world_ready(client: arcgl_diag.DiagClient, world: str, timeout: float) -> dict[str, Any]:
    status = wait_http(client, min(90.0, timeout))
    if not status.get("world_loaded"):
        client.post("/world/load", {"world_id": world})
    deadline = time.time() + timeout
    last = None
    while time.time() < deadline:
        try:
            st = client.get("/status", timeout=8)
            last = st
            if st.get("world_loaded") and st.get("ready") and st.get("voxy_enabled"):
                return st
        except Exception as e:  # noqa: BLE001
            last = str(e)
        time.sleep(2)
    raise RuntimeError(f"world '{world}' did not reach ready state: {json.dumps(last)[:500]}")


def wait_voxy_settle(client: arcgl_diag.DiagClient, seconds: float) -> dict[str, Any]:
    deadline = time.time() + seconds
    voxy: dict[str, Any] = {}
    prev_sections = None
    stable = 0
    while time.time() < deadline:
        try:
            voxy = client.get("/voxy", timeout=15)
            sections = (voxy.get("geometry") or {}).get("section_count")
            if voxy.get("render_system_present") and sections and sections == prev_sections:
                stable += 1
            else:
                stable = 0
            prev_sections = sections
            debug = " ".join(voxy.get("debug_lines") or [])
            if stable >= 2 and "SeedGen fill started" not in debug:
                # Still consume the requested settle window for deterministic warm caches.
                pass
        except Exception:
            pass
        time.sleep(2)
    try:
        return client.get("/voxy", timeout=15)
    except Exception:
        return voxy


def verify_hardware(client: arcgl_diag.DiagClient, expected_renderer: str, require_hidden: bool) -> dict[str, Any]:
    hw = client.get("/hardware", timeout=15)
    rendering = client.get("/rendering", timeout=15)
    renderer = str(hw.get("gl_renderer") or "")
    low = renderer.lower()
    if any(m in low for m in SOFTWARE_MARKERS):
        raise RuntimeError(f"software OpenGL rejected: {renderer}")
    if expected_renderer and expected_renderer.lower() not in low:
        raise RuntimeError(f"unexpected OpenGL renderer '{renderer}', expected '{expected_renderer}'")
    window = rendering.get("window") or {}
    if require_hidden:
        if window.get("glfw_visible") is not False:
            raise RuntimeError(f"headless gate failed: GLFW window is visible: {window}")
        if window.get("glfw_monitor") not in (0, None):
            raise RuntimeError(f"headless gate failed: window has a monitor: {window}")
        if window.get("glfw_iconified") is True:
            raise RuntimeError("headless gate failed: hidden window is iconified")
    return {"hardware": hw, "rendering": rendering, "window": window}


def collect_failure(run_dir: Path, session: dict[str, Any] | None, instance_dir: Path, error: str) -> Path:
    run_dir.mkdir(parents=True, exist_ok=True)
    game = instance_dir / "minecraft"
    logs = game / "logs"
    crash_dir = game / "crash-reports"
    payload: dict[str, Any] = {"occurred_at_utc": utc_now(), "error": error, "session_id": None, "artifacts": {}}
    if session:
        payload["session_id"] = session.get("session_id")
    for name, path, tail_lines in [
        ("latest_log_tail", logs / "latest.log", 120),
        ("debug_log_tail", logs / "debug.log", 80),
    ]:
        if path.exists():
            try:
                payload["artifacts"][name] = path.read_text(encoding="utf-8", errors="replace").splitlines()[-tail_lines:]
            except Exception:
                pass
    hs = sorted(game.glob("hs_err_pid*.log"), key=lambda p: p.stat().st_mtime, reverse=True)[:1]
    if hs:
        path = hs[0]
        payload["artifacts"]["hs_err_file"] = path.name
        try:
            payload["artifacts"]["hs_err_summary"] = path.read_text(encoding="utf-8", errors="replace").splitlines()[:50]
        except Exception:
            pass
    if crash_dir.exists():
        cr = sorted(crash_dir.glob("*.txt"), key=lambda p: p.stat().st_mtime, reverse=True)[:2]
        payload["artifacts"]["crash_reports"] = [p.name for p in cr]
    out = run_dir / "failure.json"
    out.write_text(json.dumps(payload, indent=2), encoding="utf-8")
    return out


def run_presentmon(exe: Path, out_csv: Path, seconds: float) -> dict[str, Any]:
    info: dict[str, Any] = {"requested": True, "exe": exe.name, "status": "not_started"}
    if not exe.exists():
        info["status"] = "missing"; return info
    out_csv.parent.mkdir(parents=True, exist_ok=True)
    args = [str(exe), "--process_name", "javaw.exe", "--output_file", str(out_csv),
            "--timed", str(max(1, int(round(seconds)))), "--terminate_after_timed", "--no_console_stats"]
    try:
        proc = subprocess.Popen(args, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, cwd=str(ROOT))
        info["pid"] = proc.pid; info["status"] = "started"; info["csv_file"] = out_csv.name
    except Exception as e:  # noqa: BLE001
        info["status"] = "failed"; info["error"] = str(e)
    return info


def main() -> int:
    ap = argparse.ArgumentParser(description="Headless-first ArcGL benchmark runner (Prism + ArcGL Diagnostics).")
    ap.add_argument("--runtime-identity", action="store_true")
    ap.add_argument("--tag", required=True)
    ap.add_argument("--scenario", default="static_terrain")
    ap.add_argument("--warmup-ms", type=int, default=3000)
    ap.add_argument("--duration-ms", type=int, default=5000)
    ap.add_argument("--runs", type=int, default=1)
    ap.add_argument("--settle-seconds", type=float, default=20.0)
    ap.add_argument("--options", default="{}", help="JSON object passed to POST /benchmark/start options")
    ap.add_argument("--world", default=DEFAULT_WORLD)
    ap.add_argument("--camera", default=None, help="JSON object or x,y,z,yaw,pitch")
    ap.add_argument("--world-state", default=None, help='JSON e.g. {"time_of_day":"6000","weather":"clear"}')
    ap.add_argument("--instance-dir", default=str(default_instance_dir()))
    ap.add_argument("--prism-exe", default=str(default_prism_exe()))
    ap.add_argument("--launch", action="store_true", help="launch Prism (hidden) instead of attaching")
    ap.add_argument("--attach", action="store_true", help="attach to an existing session file")
    ap.add_argument("--quit", action="store_true", help="gracefully quit Minecraft via API after runs")
    ap.add_argument("--no-capture", action="store_true")
    ap.add_argument("--allow-visible", action="store_true", help="do NOT use: only explicit diagnostic override; headless policy forbids routine use")
    ap.add_argument("--expect-renderer", default="Intel(R) Arc(TM) B580 Graphics")
    ap.add_argument("--timeout", type=float, default=180.0)
    ap.add_argument("--out-dir", default=str(ROOT / "reports" / "local" / "benchmarks"))
    ap.add_argument("--presentmon", default=None, help="optional PresentMon CLI path")
    args = ap.parse_args()

    if args.attach and args.launch:
        print("error: use either --launch or --attach", file=sys.stderr); return 4
    if args.runs < 1 or args.runs > 50:
        print("error: --runs must be 1..50", file=sys.stderr); return 4
    try:
        bench_opts = json.loads(args.options) if args.options else {}
        if not isinstance(bench_opts, dict): raise ValueError("options must be JSON object")
    except Exception as e:
        print(f"error: invalid --options: {e}", file=sys.stderr); return 4
    try:
        camera = None
        if args.camera:
            if args.camera.strip().startswith("{"):
                camera = json.loads(args.camera)
            else:
                vals = [float(x) for x in args.camera.split(",")]
                if len(vals) != 5: raise ValueError("expected x,y,z,yaw,pitch")
                camera = dict(zip(("x", "y", "z", "yaw", "pitch"), vals))
        world_state = json.loads(args.world_state) if args.world_state else None
    except Exception as e:
        print(f"error: invalid camera/world-state: {e}", file=sys.stderr); return 4
    if args.allow_visible:
        # Policy guard: refuse the override in this runner; hidden execution is mandatory.
        print("error: visible-window fallback is forbidden by AGENTS.md headless-first policy", file=sys.stderr); return 4

    instance_dir = Path(args.instance_dir)
    session_path = instance_dir / "minecraft" / "arcgl-diagnostics-session.json"
    out_dir = Path(args.out_dir); run_dir = out_dir / f"{dt.datetime.now().strftime('%Y%m%d-%H%M%S')}-{args.tag}"
    prism_proc: subprocess.Popen | None = None
    session: dict[str, Any] | None = None
    client: arcgl_diag.DiagClient | None = None
    exit_code = 0
    try:
        if args.launch:
            prism_exe = Path(args.prism_exe)
            if not prism_exe.exists(): raise FileNotFoundError(f"Prism executable not found: {prism_exe}")
            if session_path.exists(): session_path.unlink()
            prism_proc = hidden_popen([str(prism_exe), "--launch", DEFAULT_INSTANCE])
            deadline = time.time() + 120
            while time.time() < deadline:
                if session_path.exists():
                    try:
                        session = read_session(session_path); break
                    except Exception:
                        pass
                if prism_proc.poll() is not None:
                    time.sleep(1)
                    if session_path.exists():
                        try: session = read_session(session_path); break
                        except Exception: pass
                    raise RuntimeError(f"Prism exited before diagnostics session (exit {prism_proc.returncode})")
                time.sleep(1)
            if not session: raise RuntimeError("timed out waiting for ArcGL Diagnostics session file")
        else:
            session = read_session(session_path)
        client = make_client(session, 30.0)
        status = wait_world_ready(client, args.world, args.timeout)
        if args.settle_seconds > 0:
            wait_voxy_settle(client, args.settle_seconds)
        hw_check = verify_hardware(client, args.expect_renderer, require_hidden=True)
        if camera:
            client.post("/camera/set", camera); time.sleep(2.0)
        if world_state:
            client.post("/world/state", world_state); time.sleep(2.0)
        status = client.get("/status", timeout=15)
        if not (status.get("world_loaded") and status.get("ready") and status.get("voxy_enabled")):
            raise RuntimeError(f"post-settle readiness failed: {json.dumps(status)[:400]}")
        manifest = {
            "schema": "arcgl.benchmark.run.v1",
            "run_id": run_dir.name, "tag": args.tag, "created_at_utc": utc_now(),
            "git": git_info(),
            "runner": {"script": "tools/run_benchmark.py", "version": "1", "launch": args.launch, "attach": args.attach,
                       "hidden_policy": "glfw_visible must be false; visible fallback refused"},
            "instance": {"name": DEFAULT_INSTANCE, "world": args.world},
            "session": {k: session.get(k) for k in ("session_id", "port", "pid", "mod_version", "started_at_utc")},
            "hardware": {"gl_vendor": hw_check["hardware"].get("gl_vendor"), "gl_renderer": hw_check["hardware"].get("gl_renderer"),
                         "gl_version": hw_check["hardware"].get("gl_version"), "extension_count": hw_check["hardware"].get("extension_count"),
                         "mods": hw_check["hardware"].get("mods")},
            "window": hw_check["window"],
            "settings": hw_check["rendering"].get("options"),
            "rendering_before": {"iris_shader_pack": hw_check["rendering"].get("iris_shader_pack"),
                                 "backend_description": hw_check["rendering"].get("backend")},
            "status_before": status,
            "runs": [], "captures": [], "errors": [],
        }
        run_dir.mkdir(parents=True, exist_ok=True)
        if args.runtime_identity:
            import runtime_identity
            scenario = [args.world, world_state, camera, args.scenario, bench_opts, args.warmup_ms,
                        args.duration_ms, args.settle_seconds, manifest["settings"]]
            manifest["runtime_identity"] = runtime_identity.capture(
                instance_dir, session["pid"], scenario, manifest["hardware"])
        for idx in range(1, args.runs + 1):
            capture_info: dict[str, Any] | None = None
            if not args.no_capture:
                try:
                    cap = client.post("/framebuffer/capture", {"name": f"{args.tag}_r{idx}_capture"}, timeout=30)
                    rel = cap.get("file")
                    dst = None
                    if rel:
                        src = instance_dir / "minecraft" / rel
                        target = run_dir / f"capture_r{idx}.png"
                        if src.exists():
                            shutil.copy2(src, target); dst = target.name
                    capture_info = {k: cap.get(k) for k in ("width", "height", "bytes", "sha256", "source", "framebuffer_stats")}
                    capture_info["local_file"] = dst
                    manifest["captures"].append(capture_info)
                except Exception as e:  # noqa: BLE001
                    manifest["errors"].append({"stage": "capture", "run": idx, "error": str(e)})
            pm_info = {"requested": False}
            if args.presentmon:
                pm_info = run_presentmon(Path(args.presentmon), run_dir / f"presentmon_r{idx}.csv", (args.warmup_ms + args.duration_ms) / 1000.0 + 15)
            start = client.post("/benchmark/start", {"scenario": args.scenario, "warmup_ms": args.warmup_ms,
                                                      "duration_ms": args.duration_ms, "options": bench_opts}, timeout=15)
            bid = start.get("benchmark_id")
            if not bid: raise RuntimeError(f"benchmark start did not return benchmark_id: {start}")
            deadline = time.time() + (args.warmup_ms + args.duration_ms) / 1000.0 + 35
            job = None
            while time.time() < deadline:
                job = client.get(f"/jobs/{bid}", timeout=15)
                if job.get("state") in ("completed", "stopped", "failed"):
                    break
                time.sleep(0.5)
            if not job or job.get("state") not in ("completed", "stopped"):
                raise RuntimeError(f"benchmark failed or timed out: {json.dumps(job)[:500]}")
            metrics = client.get("/metrics", timeout=15)
            errs = client.get("/errors", timeout=15)
            run_entry = {
                "index": idx, "benchmark_id": bid, "scenario": args.scenario,
                "warmup_ms": args.warmup_ms, "duration_ms": args.duration_ms, "options": bench_opts,
                "job": job, "result": job.get("result"), "metrics_after": metrics,
                "capture": capture_info, "presentmon": pm_info,
                "errors_snapshot": {"count": errs.get("count"), "entries": (errs.get("entries") or [])[:20]},
            }
            manifest["runs"].append(run_entry)
            print(json.dumps({"run": idx, "benchmark_id": bid, "state": job.get("state"),
                              "frames": (job.get("result") or {}).get("frames"),
                              "avg_fps": (job.get("result") or {}).get("avg_fps"),
                              "low_1pct_fps": (job.get("result") or {}).get("low_1pct_fps"),
                              "gpu_avg_ms": ((job.get("result") or {}).get("gpu_time_ms") or {}).get("avg_ms")}, ensure_ascii=False))
            time.sleep(1.0)
        manifest["status_before"] = None  # avoid storing a second copy duplicate
        (run_dir / "result.json").write_text(json.dumps(manifest, indent=2), encoding="utf-8")
        print(f"saved: {run_dir / 'result.json'}")
        # Keep sanitized-friendly console summary only; tokens never leave session file.
    except Exception as e:  # noqa: BLE001
        exit_code = 3
        print(f"runner failure: {e}", file=sys.stderr)
        try:
            collect_failure(run_dir, session, instance_dir, str(e))
            print(f"failure recorded: {run_dir / 'failure.json'}", file=sys.stderr)
        except Exception as e2:  # noqa: BLE001
            print(f"failed to record failure: {e2}", file=sys.stderr)
    finally:
        if args.quit and client is not None:
            try:
                client.post("/game/quit", {}, timeout=10)
                deadline = time.time() + 25
                while time.time() < deadline and session_path.exists():
                    time.sleep(0.5)
                if session_path.exists() and session:
                    pid = int(session.get("pid", 0))
                    if pid > 0:
                        subprocess.run(["taskkill", "/PID", str(pid), "/T", "/F"], capture_output=True, timeout=10)
            except Exception:
                pass
        if prism_proc is not None and prism_proc.poll() is None:
            try:
                prism_proc.wait(timeout=10)
            except Exception:
                try: prism_proc.kill()
                except Exception: pass
    return exit_code


if __name__ == "__main__":
    raise SystemExit(main())
