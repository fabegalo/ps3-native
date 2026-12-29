"""Measure host presentation cadence in a PS3_FTRACE dump.

Select the same scene in each capture. Indices count host Present calls from
the start of each trace, independently of guest flip requests and pad reads.
A Present call is not proof of a unique frame displayed by the monitor.
Check workload before comparing cadence. Encoded records count queued D3D12
draws or Metal records, including offscreen batches. The count is null if no
batch completed in the interval. Compare traces from the same backend.
"""
import argparse
import json
import math
from pathlib import Path
import re
import statistics

# ps3emu/ps3_ftrace.h
FLIP_FIFO, FLIP_REQ, PRESENT, GPU_ENCODE = 8, 9, 10, 11
VIDEO_EDGE, AUDIO_OUT = 16, 17
TIMEBASE_HZ = 79_800_000


def clock_metrics(samples, first, last):
    """Rates from actual edges and endpoint positions, independent of game simulation."""
    result = {}
    for kind, events in samples.items():
        points = sorted(row for row in events if first <= row[0] <= last)
        if len(points) < 2 or points[-1][0] == points[0][0]:
            continue
        if any(a[1] > b[1] for a, b in zip(points, points[1:])):
            raise ValueError('Device clock moved backwards in selected interval')
        elapsed = (points[-1][0] - points[0][0]) / 1e6
        rate = (points[-1][1] - points[0][1]) / elapsed
        if kind == VIDEO_EDGE:
            result['video_edges_hz'] = (len(points) - 1) / elapsed
            result['video_clock_ratio'] = rate / TIMEBASE_HZ
            result['video_late_p95_ms'] = (sorted(p[2] for p in points)[math.ceil(.95 * len(points)) - 1]
                                           * 1000 / TIMEBASE_HZ)
        else:
            result['audio_consumed_hz'] = rate
            result['audio_queued_min_frames'] = min(p[2] for p in points)
    return result


def measure(lines, skip=0, count=None):
    """Use successive Present completions for frame intervals, in milliseconds."""
    header = re.fullmatch(r'# ps3_ftrace start_us=\S+ end_us=\S+ spans=(\d+) dropped=(\d+)',
                          next(lines, '').strip())
    if not header or int(header[2]):
        raise ValueError('Invalid header or dropped trace events')
    devices = {VIDEO_EDGE: [], AUDIO_OUT: []}
    rows = 0
    calls = []
    batches = []
    flips = {FLIP_FIFO: [], FLIP_REQ: []}
    for line in lines:
        if line.startswith('T '):
            continue
        kind, who, high, records_hex, start, end = line.split()
        rows += 1
        kind = int(kind)
        if kind not in (PRESENT, GPU_ENCODE) and kind not in flips and kind not in devices:
            continue
        start, end = float(start), float(end)
        if not 0 <= start <= end or not math.isfinite(end):
            raise ValueError('Invalid frame timestamps')
        if kind in devices:
            upper, lower, extra = int(high, 16), int(records_hex, 16), int(who)
            if not all(0 <= x <= 0xFFFFFFFF for x in (upper, lower, extra)):
                raise ValueError('Invalid device counter')
            devices[kind].append((end, upper << 32 | lower, extra))
        elif kind == PRESENT:
            calls.append((end, start))
        elif kind == GPU_ENCODE:
            records = int(records_hex, 16)
            if not 0 <= records <= 0xFFFFFFFF:
                raise ValueError('Invalid GPU record count')
            batches.append((end, records))
        else:
            flips[kind].append(end)
    if rows != int(header[1]):
        raise ValueError('Incomplete trace')
    calls.sort()
    count = len(calls) - skip if count is None else count
    if skip < 0 or count < 2 or skip + count > len(calls):
        raise ValueError(f'Select at least two complete Present calls from {len(calls)}')
    calls = calls[skip:skip + count]
    first, last = calls[0][0], calls[-1][0]
    intervals = sorted((b[0] - a[0]) / 1000 for a, b in zip(calls, calls[1:]))
    if intervals[0] <= 0:
        raise ValueError('Indistinguishable Present timestamps')
    # Count events over exactly the measured intervals (first, last].
    encoded = [n for t, n in batches if first < t <= last]
    return {
        **clock_metrics(devices, first, last),
        'present_calls': count,
        'frame_intervals': count - 1,
        'elapsed_ms': (last - first) / 1000,
        'host_fps': (count - 1) * 1e6 / (last - first),
        'frame_median_ms': statistics.median(intervals),
        'frame_p95_ms': intervals[math.ceil(0.95 * len(intervals)) - 1],
        'present_mean_ms': statistics.mean(end - start for end, start in calls) / 1000,
        'encode_batches': len(encoded),
        'encoded_records': sum(encoded) if encoded else None,
        'flip_requests': sum(first < t <= last for t in flips[FLIP_REQ]),
        'fifo_flips': sum(first < t <= last for t in flips[FLIP_FIFO]),
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('trace', type=Path)
    parser.add_argument('--skip', type=int, default=0, help='initial Present calls to skip')
    parser.add_argument('--count', type=int, help='number of Present calls to include')
    args = parser.parse_args()
    try:
        with args.trace.open(encoding='utf-8') as stream:
            print(json.dumps(measure(stream, args.skip, args.count), indent=2))
    except (ValueError, OSError) as error:
        parser.error(str(error))
