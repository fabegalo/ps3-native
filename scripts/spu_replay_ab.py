"""Compare modules on the same recorded SPU calls, without running the title.

Record once, in the scene of interest, with a module configured with
PS3_NATIVE_JOB_REPLAY=ON (the variables are described in src/native_spu_replay.inc):

  PS3_NATIVE_JOB_CAPTURE=.local/jobs.bin PS3_NATIVE_JOB_AFTER=90
  PS3_NATIVE_JOB_COUNT=120 PS3_NATIVE_JOB_EVERY=7 PS3_NATIVE_JOB_STEP=10000

Then replay the file with each module built that way from the same inventory:

  python scripts/spu_replay_ab.py .local/jobs.bin BASE.exe CANDIDATE.exe...

Every replay compares each call's final state and everything it sends out with
the recording: one difference ends the run with exit code 3. Modules take turns.
Each call counts by its time in the recording, so the total speaks for the scene
and not for the longest calls. The lowest time of a call over all rounds leaves
out what other programs did meanwhile. The ratios of the even and of the odd
rounds alone show what that leaves: a smaller difference than theirs is none.
The same module given twice measures the noise.

This times translated SPU code and the runtime it calls. It does not include
waits, contention between SPUs, the PPU or the GPU: confirm a gain in the title.
Recordings hold title data: keep them under .local/.
"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys

CALL = re.compile(r'^\[spu-job\] matched \d+ entry=(\w+) image=-?\d+ live=(\d+) best=(\d+) median=\d+ ns$', re.M)


class NotEquivalent(Exception):
    pass


def replay(module, recording, passes, timeout):
    """(entry, time in the recording, lowest time) of every call, in ns."""
    result = subprocess.run([str(module), '--replay-spu', str(recording)], capture_output=True, text=True,
                            env={**os.environ, 'PS3_NATIVE_JOB_REPEAT': str(passes)}, timeout=timeout)
    if result.returncode:
        raise NotEquivalent(f'{module}: {result.stderr.strip()[-400:] or result.returncode}')
    calls = [(entry, int(live), int(best)) for entry, live, best in CALL.findall(result.stdout)]
    if not calls:
        raise RuntimeError(f'{module}: no replayed call; was it built with PS3_NATIVE_JOB_REPLAY=ON?')
    return calls


def total(rounds):
    """Lowest time of each call over `rounds`, as a share of its time in the recording."""
    return sum(min(calls[i][2] for calls in rounds) / max(1, rounds[0][i][1]) for i in range(len(rounds[0])))


def compare(measured):
    """One entry per module, the first being the reference."""
    reference = measured[0]
    if any([c[:2] for c in calls] != [c[:2] for c in reference[0]] for rounds in measured for calls in rounds):
        raise RuntimeError('the modules did not replay the same calls')
    return [{'time': round(total(rounds), 4), 'ratio': round(total(rounds) / total(reference), 4),
             'even': round(total(rounds[::2]) / total(reference[::2]), 4),
             'odd': round(total(rounds[1::2]) / total(reference[1::2]), 4)} for rounds in measured]


def main(arguments=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument('recording', type=Path)
    parser.add_argument('modules', type=Path, nargs='+')
    parser.add_argument('--rounds', type=int, default=6, help='turns of each module (default 6, at least 2)')
    parser.add_argument('--passes', type=int, default=15, help='times each turn replays the recording (default 15)')
    parser.add_argument('--timeout', type=float, default=120, help='seconds for one turn')
    options = parser.parse_args(arguments)
    if options.rounds < 2 or options.passes < 1:
        parser.error('at least 2 rounds of 1 pass')
    modules = [module.resolve(strict=True) for module in options.modules]
    recording = options.recording.resolve(strict=True)
    measured = [[] for _ in modules]
    try:
        for turn in range(options.rounds):
            for offset in range(len(modules)):
                index = (turn + offset) % len(modules)
                measured[index].append(replay(modules[index], recording, options.passes, options.timeout))
    except NotEquivalent as error:
        print(error, file=sys.stderr)
        return 3
    print(json.dumps({'calls': len(measured[0][0]), 'modules': [
        {'module': str(module), **entry} for module, entry in zip(options.modules, compare(measured))]}, indent=2))
    return 0


if __name__ == '__main__':
    sys.exit(main())
