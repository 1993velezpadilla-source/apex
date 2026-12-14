import os
import ctypes
import subprocess
import sys
from pathlib import Path

import numpy as np
import soundfile as sf
from pedalboard import load_plugin

destination = Path('evidence')
bundle = Path(os.environ['APEX_ANTARES_BINARY'])
module = bundle/'Contents'/'x86_64-win'/bundle.name
if '--loader' in sys.argv:
    try:
        native = ctypes.WinDLL(str(module))
        print('Windows loaded module; exported GetPluginFactory:', hasattr(native,'GetPluginFactory'), flush=True)
    except OSError as error:
        print('Windows LoadLibrary error:', error, 'code', error.winerror, flush=True)
    sys.exit(0)
subprocess.run([sys.executable,__file__,'--loader'],timeout=25,check=False)
for candidate in (module, bundle):
    try:
        plugin = load_plugin(str(candidate))
        break
    except ImportError as error:
        print(f'{candidate}: {error}', flush=True)
else:
    raise RuntimeError('Neither the vendor module nor its VST3 bundle exposed a loadable instance')
print('Loaded', plugin, flush=True)
params = plugin.parameters
(destination/'parameters.txt').write_text('\n'.join(f'{k}: {p}' for k,p in params.items()),encoding='utf-8')
pitch = next((name for name in params if name == 'transpose' or name.endswith('_transpose')),None)
if not pitch:
    raise RuntimeError('No exposed transpose parameter in the loaded reference')
rate = 48000
t = np.arange(3*rate)/rate
env = np.clip(np.minimum((t-.1)/.015,(2.9-t)/.015),0,1)
signal = .25 * env * (np.sin(2*np.pi*196*t) + .38*np.sin(2*np.pi*392*t))
dry = np.stack([signal,signal]).astype('float32')
for label,norm in [('neutral',.5),('down',.2),('up',.8)]:
    params[pitch].raw_value = norm
    print(label,pitch,params[pitch],flush=True)
    y = plugin.process(dry, rate, buffer_size=256, reset=True)
    sf.write(destination/f'{label}.wav',y.T,rate,subtype='FLOAT')
    z = y[0,rate:2*rate]*np.hanning(rate)
    spec = np.abs(np.fft.rfft(z))
    hz = np.argmax(spec[30:650])+30
    print('measured fundamental candidate', hz, 'Hz, RMS',np.sqrt(np.mean(y*y)),flush=True)
