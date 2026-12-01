"""Independent, deterministic input fixtures; not a plug-in or parity test.

Run: python3 pro11_fixtures.py /private/output
Render identical WAVs through each authorized host/plugin with matched settings.
Do not distribute vendor recordings or binaries. No third-party dependencies.
"""
import argparse
import hashlib
import json
import math
import random
import struct
import wave
from pathlib import Path


def signal(case, t, rng):
    if case == 'steady':
        return 220 * 2 ** (35 / 1200), 0.25, 0.0
    if case == 'step':
        return (210 if t < 1.0 else 280), 0.25, 0.0
    if case == 'vibrato':
        return 220 * 2 ** (40 * math.sin(2 * math.pi * 5 * t) / 1200), 0.25, 0.0
    if case == 'voicing':
        if t < 0.5 or t >= 2.5:
            return 220, 0.0, 0.0
        if 1.25 <= t < 1.75:
            return 220, 0.0, rng.uniform(-0.12, 0.12)
        return 215, 0.25, 0.0
    raise ValueError(case)


def generate(folder):
    folder.mkdir(parents=True, exist_ok=True)
    manifest = {'schema': 1, 'duration_seconds': 3, 'pcm_bits': 16,
                'channels': 1, 'fixtures': [],
                'capture_notes': 'Disable host normalization and time stretch; record actual latency, block size, settings, version and routing. Use 100% wet for correction tests; compare dry and bypass separately.'}
    for rate in (44100, 48000):
        for case in ('steady', 'step', 'vibrato', 'voicing'):
            rng = random.Random(8317)
            phase = 0.0
            pcm = bytearray()
            for n in range(3 * rate):
                t = n / rate
                hz, amplitude, noise = signal(case, t, rng)
                phase = (phase + 2 * math.pi * hz / rate) % (2 * math.pi)
                envelope = min(1.0, t / 0.01, (3.0 - t) / 0.01)
                if case == 'voicing':
                    # Smooth source boundaries so input clicks are not confused with processor artifacts.
                    edges = (0.5, 1.25, 1.75, 2.5)
                    envelope *= min(1.0, min(abs(t - e) for e in edges) / 0.01)
                value = envelope * (amplitude * (math.sin(phase) + 0.35 * math.sin(2 * phase) + 0.15 * math.sin(3 * phase)) + noise)
                pcm.extend(struct.pack('<h', round(value * 32767)))
            path = folder / f'{case}_{rate}.wav'
            with wave.open(str(path), 'wb') as out:
                out.setparams((1, 2, rate, 0, 'NONE', 'not compressed'))
                out.writeframes(pcm)
            with wave.open(str(path), 'rb') as inp:
                assert (inp.getnchannels(), inp.getsampwidth(), inp.getframerate(), inp.getnframes()) == (1, 2, rate, 3 * rate)
                data = inp.readframes(inp.getnframes())
                assert data == pcm
            samples = struct.unpack('<' + 'h' * (3 * rate), pcm)
            assert max(map(abs, samples)) < 32767
            assert samples[0] == 0 and abs(samples[-1]) < 100
            manifest['fixtures'].append({'case': case, 'sample_rate': rate, 'file': path.name,
                'sha256': hashlib.sha256(path.read_bytes()).hexdigest(), 'frames': 3 * rate,
                'peak_pcm': max(map(abs, samples))})
    (folder / 'manifest.json').write_text(json.dumps(manifest, indent=2) + '\n', encoding='utf-8')
    return manifest


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    print(json.dumps(generate(args.output), indent=2))
