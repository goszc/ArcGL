"""Fresh 50-launch diagnostic study in the preconfigured hidden ArcGL Lab."""
import hashlib
import json
import os
import subprocess
import sys
import time
from pathlib import Path
from analyze_overhead import MODES as modes, RATES as rates, schedule
from run_ab_matrix import get_instance_cfg_jvm_args, split_command_line_tokens


def check_idle():
    for _ in range(30):
        probe = subprocess.run([
            "powershell.exe", "-NoProfile", "-NonInteractive", "-Command",
            "if (Get-Process java,javaw,prismlauncher -ErrorAction SilentlyContinue) {exit 8} else {exit 0}"
        ], timeout=10, creationflags=subprocess.CREATE_NO_WINDOW)
        if probe.returncode == 0:
            return
        if probe.returncode != 8:
            raise RuntimeError("process probe failed")
        time.sleep(1)
    raise RuntimeError("Java or Prism already running")



def main():
    root = Path(__file__).resolve().parents[1]
    lab = Path(os.environ['APPDATA']) / 'PrismLauncher/instances/ArcGL Lab'
    cfg = lab / 'instance.cfg'
    check_idle()
    out = root / 'reports/local' / time.strftime('overhead_%Y%m%d_%H%M%S')
    out.mkdir(parents=True)
    plan = schedule()
    orig = cfg.read_bytes()
    backup = out / 'backup.cfg'
    backup.write_bytes(orig)
    flags = split_command_line_tokens(get_instance_cfg_jvm_args(orig.decode("utf-8-sig")))
    if [f for f in flags if f.startswith("-Darcgl.headless=")] != ["-Darcgl.headless=true"]:
        raise ValueError("hidden configuration required")
    if backup.read_bytes() != orig or orig.count(b'-Darcgl.headless=true') != 1 or b'arcgl.passes' in orig:
        raise ValueError('lab config')
    (out / 'plan.json').write_text(json.dumps([plan, modes, rates]))
    for i, v in enumerate(plan):
        folder = out / str(i)
        if cfg.read_bytes() != orig:
            raise ValueError('lab changed')
        check_idle()
        folder.mkdir()
        flags = f'-Darcgl.headless=true -Darcgl.passes.mode={modes[v]} -Darcgl.passes.sample_every={rates[v]}'
        try:
            cfg.write_bytes(orig.replace(b'-Darcgl.headless=true', flags.encode()))
            subprocess.run([
                sys.executable, 'tools/run_benchmark.py', '--launch', '--quit', '--no-capture',
                '--tag', f'cycle_{i}', '--settle-seconds', '15', '--warmup-ms', '5000',
                '--duration-ms', '30000', '--camera=-2.4,110.0,244.9,180.0,15.0',
                '--out-dir', str(folder)
            ], check=True, timeout=360, cwd=root)
        finally:
            cfg.write_bytes(orig)
        f, = folder.glob('*/result.json')
        d = json.loads(f.read_bytes())
        r = d['runs'][0]['result']
        p = r['passes']
        w = d['window']
        if not (p['mode'] == modes[v] and p['sample_every'] == rates[v]
                and p['available'] == (v != 0) and r['ended_naturally']
                and r['voxy']['render_system_present'] and r['gpu_time_ms']['available']
                and w['glfw_visible'] is False and w['glfw_iconified'] is False
                and (w['width'], w['height']) == (1280, 720) and not d['errors']):
            raise ValueError(i)
        (folder / 'verified.json').write_text(json.dumps([v, r['avg_fps'], hashlib.sha256(f.read_bytes()).hexdigest()]))
        print(i, v, r['avg_fps'], flush=True)


if __name__ == "__main__":
    main()
