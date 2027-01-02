import importlib.util
from contextlib import redirect_stderr, redirect_stdout
from io import StringIO
import json
from pathlib import Path
import subprocess
import tempfile
import unittest
from unittest.mock import patch

path = Path(__file__).resolve().parents[1] / 'scripts/spu_replay_ab.py'
spec = importlib.util.spec_from_file_location('spu_replay_ab', path)
ab = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ab)


def printed(*calls):
    return ''.join(f'[spu-job] matched {i} entry={e} image=-7 live={l} best={b} median={b + 5} ns\n'
                   for i, (e, l, b) in enumerate(calls))


class ReplayTests(unittest.TestCase):
    def run_ab(self, answer):
        with tempfile.TemporaryDirectory() as folder:
            files = [Path(folder) / n for n in ('jobs.bin', 'base', 'new')]
            for f in files:
                f.write_bytes(b'')
            out, err = StringIO(), StringIO()
            with patch.object(ab.subprocess, 'run', side_effect=answer) as run, redirect_stdout(out), redirect_stderr(err):
                code = ab.main([*map(str, files), '--rounds', '2'])
            return code, out.getvalue(), err.getvalue(), [Path(c.args[0][0]).name for c in run.call_args_list]

    def test_weights_calls_by_recorded_time_and_keeps_the_lowest(self):
        noise = iter((0, 900, 0, 900))

        def answer(command, **options):
            slow = next(noise)
            self.assertEqual(options['env']['PS3_NATIVE_JOB_REPEAT'], '15')
            quick = 50 if Path(command[0]).name == 'new' else 100
            # The long call is unchanged; the short one weighs as much.
            return subprocess.CompletedProcess(command, 0, printed(('100', 1000, 1000 + slow), ('200', 100, quick + slow)), '')
        code, out, _, order = self.run_ab(answer)
        self.assertEqual((code, order), (0, ['base', 'new', 'new', 'base']))
        result = json.loads(out)
        self.assertEqual(result['calls'], 2)
        self.assertEqual([m['ratio'] for m in result['modules']], [1, .75])

    def test_a_different_result_ends_the_comparison(self):
        def answer(command, **options):
            bad = Path(command[0]).name == 'new'
            return subprocess.CompletedProcess(command, int(bad), '' if bad else printed(('100', 10, 10)),
                                               '[spu-job] mismatch at byte 7' if bad else '')
        code, out, err, _ = self.run_ab(answer)
        self.assertEqual((code, out), (3, ''))
        self.assertIn('mismatch at byte 7', err)

    def test_an_ordinary_module_is_not_a_measurement(self):
        with self.assertRaisesRegex(RuntimeError, 'PS3_NATIVE_JOB_REPLAY'):
            self.run_ab(lambda command, **options: subprocess.CompletedProcess(command, 0, '', ''))


if __name__ == '__main__':
    unittest.main()
