"""Replay without guest RAM and reject a one-byte change in an outgoing DMA."""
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
                                   'PS3_NATIVE_JOB_PC': '0x800'},
                              capture_output=True, timeout=5)

    run('record').check_returncode()
    run('play').check_returncode()
    changed = run('changed')
    if not changed.returncode or b'PUT+7' not in changed.stderr:
        raise RuntimeError(changed.stderr)
    tape.write_bytes(tape.read_bytes()[:-1])
    truncated = run('play')
    if not truncated.returncode or b'short result' not in truncated.stderr:
        raise RuntimeError(truncated.stderr)
