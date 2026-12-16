# Local hardware sampling

On a Windows system with one Intel Level Zero Sysman driver and device, run python tools/sample_sysman.py --seconds 60 > reports/local/sensors.jsonl while a diagnostic workload runs. One JSON object per sample, approximately one second apart. Read-only. Stop with Ctrl+C. No persistent service. Nonzero exit on loader or topology errors. See the [Sysman API](https://github.com/oneapi-src/level-zero/blob/master/include/zes_api.h) for types and units.

The arrays retain domain enumeration order, not stable IDs. Do not add percentages across engines. Null denotes an unavailable domain, failed read, unsupported counter or missing initial delta. Memory usage is adapter-wide. RAM and CPU are system-wide. Monotonic timestamps use the Windows performance counter and UTC is Unix ns. The first CPU, engine and power deltas require a subsequent reading.

The B580 driver 32.0.101.8991 smoke run returned three frequency domains, three engine counters and a memory module with 12782141440 bytes. RAM and CPU counters also worked. No temperature domains or usable power deltas were exposed in this session. WPR was idle and the process had medium integrity. Only the PresentMon service was found. No elevation, ETW session, global configuration change or driver change was attempted.
