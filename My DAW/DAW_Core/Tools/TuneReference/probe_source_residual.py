"""Synthetic joint source/target projection; not an audible-chorus verdict.

Requires numpy. Creates a NEW output directory with all generated inputs,
configs, captures and a report. Does not load the commercial reference.
"""
import argparse
import json
import math
from pathlib import Path
import subprocess
import wave

import numpy as np

from pcm_compare import load_capture


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('executable', type=Path)
    parser.add_argument('output', type=Path)
    args = parser.parse_args()
    root = args.output.resolve()
    root.mkdir(exist_ok=False, parents=True)
    executable = args.executable.resolve()
    rows = []
    rate = 48000
    for hz in (55.7, 83.8, 110.9, 227, 449, 997):
        for partials in (1, 4):
            name = f'{hz}-{partials}'
            t = np.arange(rate*2)/rate
            signal = np.zeros_like(t)
            for n in range(1, partials+1):
                signal += 0.22/n*np.sin(2*np.pi*hz*n*t+0.21*n)
            signal *= np.minimum(1, np.minimum(t/0.01, (2-t)/0.01))
            source = root/f'{name}.wav'
            with wave.open(str(source), 'wb') as f:
                f.setparams((1, 2, rate, 0, 'NONE', ''))
                f.writeframes((signal*32767).astype('<i2').tobytes())
            config = {'schema':1, 'engine':'tracking', 'input':str(source),
                      'output':name, 'tail_seconds':0, 'native_settings':{
                      'correction':1, 'wet':1, 'retune':0, 'humanize':0,
                      'flexTune':0, 'stability':0, 'preserveFormants':False}}
            file = root/f'{name}.json'
            file.write_text(json.dumps(config))
            subprocess.run([str(executable), str(file)], check=True,
                           capture_output=True, text=True, timeout=30)
            manifest, pcm = load_capture(root/name)
            target = 440*2**((round(69+12*math.log2(hz/440))-69)/12)
            selection = slice(int(.75*rate), int(1.75*rate))
            time = t[selection]
            columns = []
            for frequency in (hz, target):
                for n in range(1, partials+1):
                    columns.extend([np.sin(2*np.pi*frequency*n*time),
                                    np.cos(2*np.pi*frequency*n*time)])
            matrix = np.array(columns).T
            # Taper the finite observation to reduce projection from off-target
            # components at the rectangular window's sidelobes.
            window = np.hanning(len(time))
            weighted = matrix*window[:, None]
            coefficients = np.linalg.lstsq(weighted, np.asarray(pcm)[selection]*window, rcond=None)[0]
            original = float(np.linalg.norm(coefficients[:partials*2]))
            tuned = float(np.linalg.norm(coefficients[partials*2:]))
            # A known signal with NO original-frequency component demonstrates
            # how output detuning alone can contaminate this finite projection.
            control = sum(0.22/n*np.sin(2*np.pi*(target+0.5)*n*time+0.21*n)
                          for n in range(1, partials+1))
            control_fit = np.linalg.lstsq(weighted, control*window, rcond=None)[0]
            control_ratio = 20*math.log10(max(1e-12,float(np.linalg.norm(control_fit[:partials*2])))
                /max(1e-12,float(np.linalg.norm(control_fit[partials*2:]))))
            rows.append({'source_hz':hz, 'target_hz':target, 'partials':partials,
                         'input_sha256':manifest['input_sha256'],
                         'output_sha256':manifest['output_sha256'],
                         'projection_matrix_condition':float(np.linalg.cond(weighted)),
                         'detuned_target_only_control_projection_db':control_ratio,
                         'source_band_amplitude':original, 'target_band_amplitude':tuned,
                         'source_to_target_db':20*math.log10(max(1e-12,original)/max(1e-12,tuned))})
    report = {'synthetic_joint_projection_only':True, 'sample_rate':rate,
              'analysis_seconds':[0.75,1.75], 'audible_artifacts_verified':False,
              'method':'Hann-weighted joint sinusoidal least squares',
              'limitation':'Frequency drift can project into source band; this is not phase attribution or a chorus diagnosis.',
              'antares_compared':False, 'rows':rows}
    (root/'source-residual-report.json').write_text(json.dumps(report,indent=2,allow_nan=False))
    print(json.dumps(report,indent=2,allow_nan=False))


if __name__ == '__main__':
    main()
