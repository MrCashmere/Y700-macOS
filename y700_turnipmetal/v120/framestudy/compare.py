# SPDX-License-Identifier: LicenseRef-MITNC-1.1
"""Compare two offline display captures from the SAME board, build, run setup and differing visual effects."""
import argparse
import hashlib
import json
import math
from pathlib import Path

FIELDS = ('board', 'system_commit', 'graphics_commit', 'display', 'mode_hz',
          'scale_percent', 'window_px', 'interaction', 'duration_goal_s', 'evidence')
EFFECTS = {'solid', 'shadow', 'blur'}

def load(path):
    spec = json.loads(path.read_text(encoding='utf-8'))
    if spec['effect'] not in EFFECTS or spec['evidence'] not in ('synthetic', 'device'):
        raise ValueError('unknown effect or evidence type')
    for k in ('capture_id', 'board', 'system_commit', 'graphics_commit', 'display', 'interaction'):
        if not isinstance(spec[k], str) or not spec[k].strip():
            raise ValueError(f'missing {k}')
    for k in ('mode_hz', 'scale_percent', 'duration_goal_s'):
        if type(spec[k]) not in (int, float) or not math.isfinite(spec[k]) or spec[k] <= 0:
            raise ValueError(f'invalid {k}')
    wh = spec['window_px']
    if not isinstance(wh, list) or len(wh) != 2 or not all(type(x) is int and x > 0 for x in wh):
        raise ValueError('window_px requires two positive integers')
    data = (path.parent / spec['summary']).read_bytes()
    s = json.loads(data)
    if not isinstance(s, dict):
        raise ValueError('summary must be a JSON object')
    if type(s.get('trace_schema', 1)) is not int or s.get('trace_schema', 1) not in (1, 2):
        raise ValueError('unknown trace schema')
    if s['display_wrapped']:
        raise ValueError('display ring wrapped: use a shorter interaction for the same run')
    if (s['shown_frames'] < 2 or s['frame_ms']['n'] != s['shown_frames'] - 1 or
        s['flipped_frames'] + s['copied_frames'] != s['shown_frames'] or
        not math.isfinite(s['duration_s']) or s['duration_s'] <= 0):
        raise ValueError('insufficient or inconsistent shown-frame interval')
    # The legacy C printer stores this field at three decimals. Do not compare
    # captures described as 165 Hz if the underlying analyzer was configured at 120 Hz.
    if not math.isclose(2000/spec['mode_hz'], s['long_frame_threshold_ms'], rel_tol=0, abs_tol=0.000501):
        raise ValueError('analyzed refresh rate and declared panel mode disagree')
    return spec, s, hashlib.sha256(data).hexdigest()

def compare(left, right):
    a, sa, ah = load(left)
    b, sb, bh = load(right)
    if a['capture_id'] == b['capture_id'] or a['effect'] == b['effect']:
        raise ValueError('expected distinct capture IDs and different effects')
    differences = [k for k in FIELDS if a[k] != b[k]]
    if differences:
        raise ValueError('unmatched capture setup: ' + ', '.join(differences))
    # Different labels or paths do not establish independent device captures.
    # Two truly independent runs can have identical aggregates too. Do not
    # call either a device effect or fraud: the supplied evidence is inconclusive.
    if a['evidence'] == 'device' and ah == bh:
        raise ValueError('inconclusive: byte-identical device summaries cannot establish independent captures')
    if a['evidence'] == 'device' and sa == sb:
        raise ValueError('inconclusive: equivalent device summaries cannot establish independent captures')
    if sa.get('trace_schema', 1) != sb.get('trace_schema', 1):
        raise ValueError('unmatched trace schemas: legacy shown events and v2 new frames are different metrics')
    if max(sa['duration_s'], sb['duration_s']) > 1.25 * min(sa['duration_s'], sb['duration_s']):
        raise ValueError('observed shown intervals differ by more than 25 percent')
    def data(s):
        return {'shown_event_hz': (s['shown_frames'] - 1) / s['duration_s'],
                'frame_p95_ms': s['frame_ms']['p95'],
                'active_vsync_mean_ms': s['active_vsync_ms']['mean'] if s['active_vsync_ms']['n'] else None,
                'late_gpu_retire_observations': s['late_gpu_retire_observations'],
                'vsync_discontinuities': s['vsync_discontinuities'],
                'gpu_ring_wrapped': bool(s['gpu_wrapped'])}
    l, r = data(sa), data(sb)
    return {'schema': 1, 'scope': 'from first to last shown event only; excludes leading/trailing stalls; not GPU throughput or panel scanout proof',
            'evidence': a['evidence'], 'trace_schema': sa.get('trace_schema', 1), 'paired_controls': {k: a[k] for k in FIELDS},
            'left': {'id': a['capture_id'], 'effect': a['effect'], 'summary_sha256': ah, **l},
            'right': {'id': b['capture_id'], 'effect': b['effect'], 'summary_sha256': bh, **r},
            'right_minus_left_shown_event_hz': r['shown_event_hz'] - l['shown_event_hz'],
            'right_minus_left_frame_p95_ms': r['frame_p95_ms'] - l['frame_p95_ms']}

def main():
    p = argparse.ArgumentParser(description=__doc__)
    p.add_argument('left', type=Path); p.add_argument('right', type=Path)
    args = p.parse_args()
    try:
        print(json.dumps(compare(args.left, args.right), allow_nan=False, indent=2))
    except (OSError, KeyError, TypeError, ValueError) as exc:
        p.exit(2, f'frame-profile: {exc}\n')
if __name__ == '__main__':
    main()
