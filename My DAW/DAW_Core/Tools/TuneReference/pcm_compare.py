"""Paired PCM measurements, not perceptual or Antares-parity certification."""
import argparse
import array
import hashlib
import json
import math
from pathlib import Path
import struct
import sys


def sha256(path):
    with Path(path).open('rb') as stream:
        return hashlib.file_digest(stream, 'sha256').hexdigest()


def read_wav(path):
    data = Path(path).read_bytes()
    if data[:4] != b'RIFF' or data[8:12] != b'WAVE':
        raise ValueError('Requires RIFF WAVE')
    fmt = pcm = None
    pos = 12
    while pos + 8 <= len(data):
        tag, size = struct.unpack_from('<4sI', data, pos)
        pos += 8
        if pos + size > len(data):
            raise ValueError('Truncated WAV chunk')
        if tag == b'fmt ':
            fmt = data[pos:pos+size]
        elif tag == b'data':
            pcm = data[pos:pos+size]
        pos += size + (size & 1)
    if fmt is None or pcm is None or len(fmt) < 16:
        raise ValueError('Missing WAV format/data')
    kind, channels, rate, _, align, bits = struct.unpack_from('<HHIIHH', fmt)
    if kind == 0xFFFE and len(fmt) >= 40:
        kind = struct.unpack_from('<H', fmt, 24)[0]
    if channels not in (1, 2) or align != channels*(bits//8) or len(pcm) % align:
        raise ValueError('Unsupported/truncated PCM layout')
    if kind == 3 and bits == 32:
        samples = array.array('f')
        samples.frombytes(pcm)
        if sys.byteorder != 'little':
            samples.byteswap()
    elif kind == 1 and bits == 16:
        ints = array.array('h')
        ints.frombytes(pcm)
        if sys.byteorder != 'little':
            ints.byteswap()
        samples = array.array('f', (v/32768 for v in ints))
    else:
        raise ValueError('Requires PCM16 or IEEE float32 WAV')
    if not all(math.isfinite(v) for v in samples):
        raise ValueError('Nonfinite PCM')
    return rate, channels, samples


def load_capture(folder):
    folder = Path(folder)
    manifest = json.loads((folder/'manifest.json').read_text())
    if manifest.get('schema') != 1 or manifest.get('capture_complete') is not True:
        raise ValueError('Refusing incomplete capture')
    if sha256(folder/'output.wav') != manifest['output_sha256']:
        raise ValueError('Output hash mismatch')
    rate, channels, samples = read_wav(folder/'output.wav')
    if rate != manifest['sample_rate'] or channels != manifest['channels']:
        raise ValueError('Manifest/audio format mismatch')
    if len(samples) != channels*manifest['output_samples']:
        raise ValueError('Manifest/audio length mismatch')
    delay = manifest['latency_samples_reported']
    if not isinstance(delay, int) or delay < 0:
        raise ValueError('Invalid reported latency')
    return manifest, samples


def compare(left_folder, right_folder):
    lm, left = load_capture(left_folder)
    rm, right = load_capture(right_folder)
    for key in ('input_sha256', 'sample_rate', 'channels', 'input_samples', 'offline'):
        if lm[key] != rm[key]:
            raise ValueError(f'Incomparable capture field: {key}')
    channels = lm['channels']
    lo = lm['latency_samples_reported']*channels
    ro = rm['latency_samples_reported']*channels
    size = min(len(left)-lo, len(right)-ro, lm['input_samples']*channels)
    if size <= 0:
        raise ValueError('No common latency-aligned audio')
    delta = energy_l = energy_r = cross = peak_error = 0.0
    step_l = step_r = 0.0
    for i in range(size):
        a, b = left[lo+i], right[ro+i]
        difference = a-b
        delta += difference*difference
        energy_l += a*a
        energy_r += b*b
        cross += a*b
        peak_error = max(peak_error, abs(difference))
        if i >= channels:
            step_l = max(step_l, abs(a-left[lo+i-channels]))
            step_r = max(step_r, abs(b-right[ro+i-channels]))
    return {
        'schema': 1,
        'measurement_only_no_parity_verdict': True,
        'alignment': 'reported plugin delay only; not measured hardware/onset latency',
        'common_frames': size//channels,
        'rms_difference': math.sqrt(delta/size),
        'peak_difference': peak_error,
        'normalized_cross_correlation': cross/math.sqrt(energy_l*energy_r)
            if energy_l > 0 and energy_r > 0 else None,
        'left_rms': math.sqrt(energy_l/size),
        'right_rms': math.sqrt(energy_r/size),
        'left_max_adjacent_sample_step': step_l,
        'right_max_adjacent_sample_step': step_r,
        'step_metric_is_not_an_audible_click_detector': True,
        'settings_must_be_reviewed_for_equivalence': True,
        'left_engine': lm['engine'], 'right_engine': rm['engine'],
        'left_reported_delay': lm['latency_samples_reported'],
        'right_reported_delay': rm['latency_samples_reported'],
    }


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('left')
    parser.add_argument('right')
    args = parser.parse_args()
    print(json.dumps(compare(args.left, args.right), indent=2, allow_nan=False))
