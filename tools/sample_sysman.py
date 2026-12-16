"""Read-only Windows Level Zero Sysman sampler for a single Intel device."""
import argparse
import ctypes as c
import json
import time
from pathlib import Path
import os

U, H, D, Q = c.c_uint, c.c_void_p, c.c_double, c.c_uint64


class Frequency(c.Structure):
    _fields_ = [("stype", U), ("next", H), ("voltage", D), ("request", D), ("tdp", D),
                ("efficient", D), ("actual", D), ("throttle", U)]


class Memory(c.Structure):
    _fields_ = [("stype", U), ("next", H), ("health", U), ("free", Q), ("size", Q)]


def handles(fn, *args):
    n = U()
    if fn(*args, c.byref(n), None) or not 0 < n.value <= 512:
        return []
    data = (H * n.value)()
    if fn(*args, c.byref(n), data):
        return []
    return [H(x) for x in data[:n.value]]


class Ram(c.Structure):
    _fields_ = [("length", U), ("load", U), ("total", Q), ("available", Q), ("other", Q * 5)]


def host():
    ram = Ram()
    ram.length = c.sizeof(ram)
    success = c.windll.kernel32.GlobalMemoryStatusEx(c.byref(ram))
    idle, kernel, user = Q(), Q(), Q()
    ok = c.windll.kernel32.GetSystemTimes(c.byref(idle), c.byref(kernel), c.byref(user))
    ticks = (idle.value, kernel.value + user.value) if ok else None
    return ram.total - ram.available if success else None, ticks


def sample(seconds):
    api = c.WinDLL(str(Path(os.environ["SystemRoot"]) / "System32/ze_loader.dll"))
    if api.zesInit(0):
        raise RuntimeError("Sysman unavailable")
    driver, = handles(api.zesDriverGet)
    device, = handles(api.zesDeviceGet, driver)
    domains = {
        "mhz": ("FrequencyDomains", api.zesFrequencyGetState, lambda: Frequency(0x1b)),
        "temperature_c": ("TemperatureSensors", api.zesTemperatureGetState, D),
        "memory": ("MemoryModules", api.zesMemoryGetState, lambda: Memory(0x1e)),
        "watts": ("PowerDomains", api.zesPowerGetEnergyCounter, Q * 2),
        "engine_pct": ("EngineGroups", api.zesEngineGetActivity, Q * 2),
    }
    groups = {k: handles(getattr(api, "zesDeviceEnum" + v[0]), device) for k, v in domains.items()}
    previous = {}
    last = None
    for _ in range(seconds):
        row = {"utc_ns": time.time_ns(), "monotonic_ns": time.perf_counter_ns()}
        for key, (_, fn, factory) in domains.items():
            values = []
            for i, handle in enumerate(groups[key]):
                data = factory()
                value = None
                if not fn(handle, c.byref(data)):
                    if key == "mhz":
                        value = data.actual if data.actual >= 0 else None
                    elif key == "temperature_c":
                        value = data.value
                    elif key == "memory":
                        if data.size and data.free <= data.size:
                            value = dict(used_bytes=data.size - data.free, total_bytes=data.size)
                    else:
                        old, stamp = previous.get((key, i), data)
                        previous[key, i] = tuple(data)
                        if data[1] > stamp and data[0] >= old:
                            value = (data[0] - old) / (data[1] - stamp)
                            if key == "engine_pct":
                                value *= 100
                values.append(value)
            row[key] = values or None
        row["ram_used_bytes"], ticks = host()
        row["cpu_pct"] = None
        if ticks and last and ticks[1] > last[1]:
            row["cpu_pct"] = 100 * (1 - (ticks[0] - last[0]) / (ticks[1] - last[1]))
        last = ticks
        yield row
        time.sleep(1)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--seconds", type=int, default=60)
    for record in sample(parser.parse_args().seconds):
        print(json.dumps(record, allow_nan=False), flush=True)
