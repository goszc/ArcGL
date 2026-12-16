"""Local, content-addressed identities for paired Windows launches."""
import hashlib
import json
from pathlib import Path
import re
import subprocess

ROOT = Path(__file__).resolve().parents[1]
COMMON = {"java", "jvm", "driver", "diagnostics", "voxy", "iris", "sodium",
          "mods", "settings", "scenario", "source", "jvm_options"}
LANE = {"provider", "provider_config"}


def digest(data):
    if not isinstance(data, bytes):
        data = json.dumps(data, sort_keys=True, allow_nan=False, separators=(",", ":")).encode()
    return hashlib.sha256(data).hexdigest()


def file_hash(path):
    with path.open("rb") as f:
        return hashlib.file_digest(f, "sha256").hexdigest()


def source_identity():
    tree = subprocess.check_output(["git", "ls-tree", "-rz", "HEAD"], cwd=ROOT, timeout=10)
    return digest([entry.hex() for entry in tree.split(b"\0") if entry and
                   not documentation(entry.split(b"\t", 1)[1])])


def documentation(name):
    return (name.endswith(b".md") and (b"/" not in name or name.startswith((b"docs/", b"reports/")))) or (
        name.startswith(b"reports/benchmarks/") and name.endswith(b".json"))


def modules(pid):
    command = (f"$ErrorActionPreference='Stop'; (Get-Process -Id {int(pid)}).Modules | "
               "ForEach-Object { $_.FileName } | ConvertTo-Json -Compress")
    raw = subprocess.check_output(["powershell.exe", "-NoProfile", "-NonInteractive", "-Command", command],
                                  creationflags=subprocess.CREATE_NO_WINDOW, timeout=15)
    return [Path(x) for x in json.loads(raw.decode("oem"))]


def config_identity(game):
    values = {}
    for rel in ("options.txt", "config/iris.properties", "config/voxy-config.json",
                "config/sodium-options.json", "config/sodium-mixins.properties", "config/voxyseedgen.json"):
        path = game / rel
        if path.suffix == ".properties":
            # Java Properties.store emits a fresh date comment at every startup.
            values[rel] = digest([line.hex() for line in path.read_bytes().splitlines()
                                  if not line.startswith((b"#", b"!"))])
        else:
            values[rel] = file_hash(path)
    return digest(values)


def capture(instance, pid, scenario, hardware):
    game = instance / "minecraft"
    loaded = modules(pid)

    def module(pattern):
        path, = [p for p in loaded if re.fullmatch(pattern, p.name, re.I)]
        return path

    java = module(r"javaw?\.exe")
    jvm = module(r"jvm\.dll")
    driver = module(r"ig.*icd64\.dll")
    jars = {p.name.lower(): file_hash(p) for p in (game / "mods").glob("*.jar")}
    identity = {}
    for key, prefix in (("diagnostics", "arcgl-diagnostics-"), ("voxy", "voxy-"),
                        ("iris", "iris-fabric-"), ("sodium", "sodium-fabric-")):
        identity[key], = [v for k, v in jars.items() if k.startswith(prefix)]
    cfg = (instance / "instance.cfg").read_text(encoding="utf-8-sig")
    args, = re.findall(r"^JvmArgs=(.*)$", cfg, re.M)
    provider = [p for p in loaded if p.name.lower() == "arcgl_gl.dll"]
    if provider:
        dll, = provider
        lane = {"provider": file_hash(dll), "provider_config": file_hash(dll.with_name("arcgl.cfg"))}
    else:
        lane = {"provider": "native", "provider_config": "native"}
    options = re.sub(r'-Dorg\.lwjgl\.opengl\.libname=[^"\s]+', '', args)
    flag = "-Darcgl.experimental.rasterElection=true"
    if flag in options.strip('"').split():
        proof = "RasterTrial sha=665d97570682bc922011c2252d17d41995706178e546a692a3614b9686cf1873 enabled=true"
        log = (game / "logs/latest.log").read_text(encoding="utf-8", errors="replace")
        if proof not in log or "RasterTrial sha=" in log.replace(proof, ""):
            raise ValueError("missing or inconsistent raster shader activation")
        lane["raster_election"] = digest(proof)
        options = " ".join(t for t in options.strip('"').split() if t != flag)
    identity.update(java=file_hash(java), jvm=file_hash(jvm),
                    driver=digest([file_hash(driver), hardware["gl_version"]]),
                    mods=digest(jars), settings=config_identity(game), scenario=digest(scenario),
                    source=source_identity(), jvm_options=digest(" ".join(options.strip('" ').split())))
    return {"common": identity, "lane": lane, "sha256": digest([identity, lane])}


def validate(record, variant, dll_hash, cfg_hash, raster=False):
    if not isinstance(record, dict):
        return False
    common, lane = record.get("common"), record.get("lane")
    if not isinstance(common, dict) or not isinstance(lane, dict):
        return False
    expected = {"provider": dll_hash, "provider_config": cfg_hash}
    if variant == "A":
        expected = dict.fromkeys(LANE, "native")
    elif not all(re.fullmatch("[a-f0-9]{64}", str(v)) for v in expected.values()):
        return False
    if raster:
        if variant != "D":
            return False
        expected["raster_election"] = digest(
            "RasterTrial sha=665d97570682bc922011c2252d17d41995706178e546a692a3614b9686cf1873 enabled=true")
    return (set(common) == COMMON and all(re.fullmatch("[a-f0-9]{64}", str(v)) for v in common.values())
            and lane == expected and record.get("sha256") == digest([common, lane]))
