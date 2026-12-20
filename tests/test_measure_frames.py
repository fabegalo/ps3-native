import importlib.util
from io import StringIO
from pathlib import Path
import unittest

path = Path(__file__).resolve().parents[1] / 'scripts/measure_frames.py'
spec = importlib.util.spec_from_file_location('measure_frames', path)
frames = importlib.util.module_from_spec(spec)
spec.loader.exec_module(frames)


TRACE = """# ps3_ftrace start_us=0.000 end_us=90000.000 spans=8 dropped=0
T 1 main
10 0 0 0 1000 2000
10 0 0 0 3000 5000
9 0 0 0 5000 5000
8 0 1 0 6000 6000
10 0 0 0 64000 65000
9 0 1 0 64000 64000
10 0 0 0 25000 25000
15 1 abc f 9000 9900
"""


class FrameTests(unittest.TestCase):
    def test_host_cadence_is_independent_of_flip_and_input_events(self):
        result = frames.measure(StringIO(TRACE), skip=1, count=3)
        self.assertEqual(result['present_calls'], 3)
        self.assertEqual(result['frame_intervals'], 2)
        self.assertEqual(result['elapsed_ms'], 60)
        self.assertAlmostEqual(result['host_fps'], 2 / 0.060)
        self.assertEqual(result['frame_median_ms'], 30)
        self.assertEqual(result['frame_p95_ms'], 40)
        self.assertEqual(result['present_mean_ms'], 1)
        self.assertEqual(result['flip_requests'], 1)
        self.assertEqual(result['fifo_flips'], 1)

    def test_no_guest_flip_hooks_or_offscreen_batches_counted_as_presents(self):
        trace = TRACE.replace('\n9 ', '\n11 ').replace('\n8 ', '\n11 ')
        result = frames.measure(StringIO(trace))
        self.assertEqual(result['present_calls'], 4)
        self.assertEqual(result['flip_requests'], 0)
        self.assertEqual(result['fifo_flips'], 0)

    def test_rejects_incomplete_samples(self):
        for trace in (TRACE.replace('dropped=0', 'dropped=2'), TRACE.replace('spans=8', 'spans=9'),
                      TRACE.replace('64000 65000', '66000 65000')):
            with self.assertRaises(ValueError):
                frames.measure(StringIO(trace))
        for skip, count in ((0, 1), (-1, 2), (2, 3)):
            with self.assertRaises(ValueError):
                frames.measure(StringIO(TRACE), skip, count)
