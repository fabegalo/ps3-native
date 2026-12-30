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
    def test_fifo_breakdown_clips_overlaps_to_selected_presents(self):
        # Selected window 5..65 ms, two intervals. The nested GPU wait
        # begins during encoding and ends during Present.
        trace = TRACE.replace('spans=8', 'spans=15') + (
            '7 0 0 0 24000 40000\n'
            '7 0 0 0 0 26000\n'
            '7 0 0 0 60000 75000\n'
            '4 1 0 0 10000 30000\n'
            '4 2 0 0 20000 50000\n'
            '11 0 0 0 59000 64000\n'
            '12 0 0 0 63000 64500\n')
        result = frames.measure(StringIO(trace), skip=1, breakdown=True)
        self.assertEqual(result['rsx_drain_ms'], 20)
        self.assertEqual(result['rsx_drain_gpu_wait_ms'], .75)
        self.assertEqual(result['rsx_drain_present_ms'], .25)
        self.assertEqual(result['rsx_drain_encode_ms'], 1.5)
        self.assertEqual(result['rsx_drain_other_ms'], 17.5)
        self.assertEqual(result['rsx_drain_spu_overlap_ms'], 15)
        self.assertEqual(result['spu_busy_wall_ms'], 20)
        self.assertEqual(result['spu_busy_sum_ms'], 25)
        self.assertEqual(result['rsx_drain_six_spus_ms'], 0)
        self.assertNotIn('rsx_drain_ms', frames.measure(StringIO(trace)))

    def test_six_distinct_spus_during_fifo_drain(self):
        trace = TRACE.replace('spans=8', 'spans=16') + '7 0 0 0 1000 30000\n'
        for lane in (1, 2, 3, 4, 5, 5):
            trace += f'4 {lane} 0 0 2000 35000\n'
        trace += '4 6 0 0 18000 36000\n'
        result = frames.measure(StringIO(trace), breakdown=True)
        self.assertEqual(result['spu_busy_sum_ms'], 61)
        self.assertEqual(result['rsx_drain_six_spus_ms'], 4)

    def test_missing_drain_is_not_a_measured_zero(self):
        self.assertNotIn('rsx_drain_ms', frames.measure(StringIO(TRACE), breakdown=True))
        trace = TRACE.replace('15 1 abc f 9000 9900', '7 0 0 0 80000 85000')
        self.assertEqual(frames.measure(StringIO(trace), breakdown=True)['rsx_drain_ms'], 0)
        with self.assertRaises(ValueError):
            frames.measure(StringIO(trace.replace('80000 85000', '80000 0')), breakdown=True)

    def test_video_and_audio_use_independent_device_progress(self):
        trace = TRACE.replace('spans=8', 'spans=13') + (
            '16 79800 1 0 24000 24000\n'
            '16 0 1 0 4000 4000\n'
            '17 512 0 ffffffff 5000 5000\n'
            '17 128 1 3bf 25000 25000\n'
            '17 0 0 0 66000 66000\n')
        trace = trace.replace('16 79800 1 0', f'16 79800 1 {1596000:x}')
        result = frames.measure(StringIO(trace))
        self.assertEqual(result['video_edges_hz'], 50)
        self.assertEqual(result['video_clock_ratio'], 1)
        self.assertEqual(result['video_late_p95_ms'], 1)
        self.assertEqual(result['audio_consumed_hz'], 48000)
        self.assertEqual(result['audio_queued_min_frames'], 128)
        self.assertNotIn('audio_consumed_hz', frames.measure(StringIO(TRACE)))
        with self.assertRaises(ValueError):
            frames.measure(StringIO(trace.replace('17 128 1 3bf', '17 128 0 0')))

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

    def test_workload_counts_completed_batches_between_present_boundaries(self):
        trace = TRACE.replace('spans=8', 'spans=12') + (
            '11 0 0 ff 2000 5000\n'      # At the first completion, excluded.
            '11 0 1 10 60000 65000\n'    # At the last completion, included.
            '11 0 0 b 4000 9000\n'       # Offscreen, recorded out of order.
            '11 0 1 31 64000 66000\n')   # Still encoding at the last completion.
        result = frames.measure(StringIO(trace), skip=1, count=3)
        self.assertEqual(result['encode_batches'], 2)
        self.assertEqual(result['encoded_records'], 27)
        self.assertEqual(result['present_calls'], 3)
        self.assertEqual(result['elapsed_ms'], 60)

    def test_missing_workload_is_distinct_from_an_empty_batch(self):
        self.assertIsNone(frames.measure(StringIO(TRACE))['encoded_records'])
        empty = TRACE.replace('15 1 abc f', '11 0 0 0')
        self.assertEqual(frames.measure(StringIO(empty))['encoded_records'], 0)
        for count in ('-1', '100000000', 'xyz'):
            with self.assertRaises(ValueError):
                frames.measure(StringIO(TRACE.replace('15 1 abc f', '11 0 0 ' + count)))

    def test_rejects_incomplete_samples(self):
        for trace in (TRACE.replace('dropped=0', 'dropped=2'), TRACE.replace('spans=8', 'spans=9'),
                      TRACE.replace('64000 65000', '66000 65000')):
            with self.assertRaises(ValueError):
                frames.measure(StringIO(trace))
        for skip, count in ((0, 1), (-1, 2), (2, 3)):
            with self.assertRaises(ValueError):
                frames.measure(StringIO(TRACE), skip, count)
