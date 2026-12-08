import subprocess
import sys

for mode in ("unknown_source", "unknown_destination", "no_backend", "overlap", "bounds", "pitch", "untiled_destination", "cpu_read"):
    result = subprocess.run([sys.argv[1], "color_local_" + mode], capture_output=True, timeout=30)
    reason = b"compressed RSX memory access" if mode == "cpu_read" else b"compressed colour transfer requires a valid initialized GPU source"
    if result.returncode != 86 or reason not in result.stderr:
        raise AssertionError((mode, result.returncode, result.stdout[-1200:], result.stderr[-1800:]))
print("Local colour copy rejects unknown data, unsupported aliases/layouts and physical compressed CPU reads")
