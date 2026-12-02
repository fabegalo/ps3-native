import subprocess
import sys
import tempfile
from pathlib import Path

with tempfile.TemporaryDirectory(prefix='ps3-input-') as directory:
    command=Path(directory)/'input.txt'
    for mode,expected in (('automation',0),('automation_bad',86)):
        result=subprocess.run([sys.argv[1],mode,str(command)],capture_output=True,timeout=5)
        if result.returncode!=expected:
            raise AssertionError((mode,result.returncode,result.stderr[-2000:]))
        if expected and command.read_bytes()!=b'0x10000 500\n':
            raise AssertionError('Invalid input command was consumed')
print('HID automation: bounded press/release, physical state preservation and invalid command rejection')
