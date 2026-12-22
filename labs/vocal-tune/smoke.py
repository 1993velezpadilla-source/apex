"""Check that a clean host can load the actual VST3, with no transfer armed."""
from pathlib import Path
import numpy as np
from pedalboard import load_plugin

module = Path("vocal-build/ApexVocalTune_artefacts/Release/VST3/APEX Vocal Tune.vst3")
fx = load_plugin(str(module.resolve()))
assert "Vocal Tune" in fx.name, fx.name
for rate in (44100, 48000, 96000):
    t = np.arange(4101) / rate
    dry = np.stack((np.sin(220 * 2 * np.pi * t), np.cos(330 * 2 * np.pi * t))).astype(np.float32) * 0.1
    for size in (64, 512, 2048):
        wet = fx.process(dry.copy(), rate, buffer_size=size, reset=True)
        np.testing.assert_allclose(wet, dry, rtol=0, atol=1e-6)
print("Vocal Tune VST3 loaded, 9 unarmed dry-path checks passed")
