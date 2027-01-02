"""Replay sampled calls without guest RAM and reject a one-byte change in an outgoing DMA."""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

with tempfile.TemporaryDirectory() as folder:
    tape = Path(folder) / 'call.bin'

    def run(mode):
        return subprocess.run([sys.argv[1], 'job_' + mode, tape],
                              env={**os.environ, 'PS3_NATIVE_JOB_CAPTURE': str(tape),
                                   'PS3_NATIVE_JOB_PC': '0x800', 'PS3_NATIVE_JOB_COUNT': '2',
                                   'PS3_NATIVE_JOB_EVERY': '2', 'PS3_NATIVE_JOB_REPEAT': '3'},
                              capture_output=True, timeout=5)

    recorded = run('record')
    recorded.check_returncode()
    played = run('play')
    played.check_returncode()
    if recorded.stderr.count(b' captured ') != 2 or played.stdout.count(b' matched ') != 2:
        raise RuntimeError((recorded.stderr, played.stdout))
    changed = run('changed')
    if not changed.returncode or b'PUT+7' not in changed.stderr:
        raise RuntimeError(changed.stderr)
    tape.write_bytes(tape.read_bytes()[:-9])    # the time of the call and a byte of its result
    truncated = run('play')
    if not truncated.returncode or b'short result' not in truncated.stderr:
        raise RuntimeError(truncated.stderr)
