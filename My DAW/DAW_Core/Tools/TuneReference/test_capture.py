"""End-to-end file/PCM/identity checks; fixture checks do not certify Antares."""
import argparse
import array
import hashlib
import json
import math
from pathlib import Path
import shutil
import struct
import subprocess
import tempfile
import wave

from pcm_compare import compare, load_capture, read_wav, sha256


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('executable', type=Path)
    parser.add_argument('--external-plugin', type=Path)
    args = parser.parse_args()
    executable = args.executable.resolve()
    count = 0
    with tempfile.TemporaryDirectory(prefix='apex-tune-reference-') as directory:
        root = Path(directory)

        def run(config, success=True):
            nonlocal count
            count += 1
            file = root/f'config-{count}.json'
            file.write_text(json.dumps(config))
            result = subprocess.run([str(executable), str(file)], text=True,
                                    capture_output=True, timeout=90)
            assert (result.returncode == 0) is success, (result.stdout, result.stderr)
            return root/config['output']

        rate = 48000
        frames = rate + 37  # partial final callback must remain exact
        for channels in (1, 2):
            ints = array.array('h')
            for i in range(frames):
                signal = int(10000*math.sin(2*math.pi*227*i/rate))
                if rate//3 < i < rate//3+700:
                    signal = 0
                ints.append(signal)
                if channels == 2:
                    ints.append(-signal//2)
            source = root/f'voice-{channels}.wav'
            with wave.open(str(source), 'wb') as output:
                output.setparams((channels, 2, rate, 0, 'NONE', ''))
                output.writeframes(ints.tobytes())
            _, _, dry = read_wav(source)
            base = {'schema':1, 'engine':'gain-fixture', 'input':str(source),
                    'tail_seconds':0, 'fixture_gain':0.5, 'offline':False}
            folders = []
            for block in (1, 128, 2048):
                config = dict(base, output=f'gain-{channels}-{block}', block_size=block)
                folder = run(config)
                manifest, pcm = load_capture(folder)
                assert manifest['input_sha256'] == sha256(source)
                assert manifest['input_samples'] == frames
                assert manifest['output_samples'] == frames
                assert max(abs(a*0.5-b) for a,b in zip(dry, pcm)) == 0
                assert len(pcm) == len(dry)
                folders.append(folder)
            assert compare(folders[0], folders[2])['peak_difference'] == 0
            sentinel = folders[0]/'sentinel'
            sentinel.write_text('preserve')
            run(dict(base, output=folders[0].name), success=False)
            assert sentinel.read_text() == 'preserve'
            for block in (0, 2049, 1.5):
                run(dict(base, output=f'bad-{channels}-{block}', block_size=block), False)
            run(dict(base, output=f'unknown-{channels}', invented_setting=1), False)
            run(dict(base, output=f'bool-{channels}', offline=1), False)
            # Real production Tracking core, independent host partitions.
            native = {'schema':1, 'engine':'tracking', 'input':str(source),
                      'tail_seconds':0.1, 'native_settings':{'correction':1,
                      'retune':0, 'humanize':0, 'flexTune':0, 'stability':0}}
            first = run(dict(native, output=f'tracking-{channels}-1', block_size=1))
            second = run(dict(native, output=f'tracking-{channels}-128', block_size=128))
            result = compare(first, second)
            assert result['peak_difference'] == 0
            _, native_pcm = load_capture(first)
            assert max(abs(a-b) for a,b in zip(dry,native_pcm)) > 0.02
            bad = root/f'tampered-{channels}'
            shutil.copytree(first, bad)
            with (bad/'output.wav').open('ab') as stream:
                stream.write(b'tamper')
            try:
                load_capture(bad)
            except ValueError:
                pass
            else:
                raise AssertionError('Accepted stale/tampered evidence')

        if args.external_plugin:
            plugin = str(args.external_plugin.resolve())
            inspect = run({'schema':1,'engine':'vst3','plugin':plugin,
                           'inspect_only':True,'output':'vst3-inspect'})
            manifest = json.loads((inspect/'manifest.json').read_text())
            params = manifest['parameters_before']
            assert manifest['inspection_complete'] is True and len(params)>0
            ids = [row['id'] for row in params]
            assert all(ids) and len(ids) == len(set(ids))
            # Exercise real native-ID lookup and value transmission, without guessing IDs.
            selected = next(row for row in params if row['automatable'])
            capture = run({'schema':1,'engine':'vst3','plugin':plugin,
                           'input':str(root/'voice-2.wav'),'output':'external-capture',
                           'parameters':{selected['id']:selected['normalized']}})
            cm, _ = load_capture(capture)
            assert cm['rms'] > 1e-5 and cm['peak'] < 10
            run({'schema':1,'engine':'vst3','plugin':plugin,
                 'input':str(root/'voice-2.wav'),'output':'external-unknown-id',
                 'parameters':{'INVALID_PARAMETER_ID':0.5}}, False)
    print(json.dumps({'capture_invocations_checked':count,
                      'production_tracking_partition_error':0,
                      'real_vst3_canary':bool(args.external_plugin),
                      'antares_runtime_tested':False,'pass':True}))


if __name__ == '__main__':
    main()
