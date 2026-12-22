"""Check that a clean host can load the actual VST3, with no transfer armed."""
from pathlib import Path
import json5
import numpy as np
from pedalboard import load_plugin

module = Path("vocal-build/ApexVocalTune_artefacts/Release/VST3/APEX Vocal Tune.vst3")
binary = module / "Contents" / "x86_64-win" / module.name
assert binary.is_file(), binary
metadata = module / "Contents" / "Resources" / "moduleinfo.json"
manifest = json5.loads(metadata.read_text(encoding="utf-8-sig"))
assert any(c["Category"] == "Audio Module Class" and c["Name"] == "APEX Vocal Tune"
           for c in manifest["Classes"]), manifest
try:
    fx = load_plugin(str(module.resolve()), initialization_timeout=30)
    print("Host opened the bundle")
except ImportError as error:
    # Windows Pedalboard also accepts a direct module path, as in labs/gate.
    print("Directory scan:", error)
    fx = load_plugin(str(binary.resolve()), initialization_timeout=30)
    print("Host opened the x64 module inside the bundle")
assert "Vocal Tune" in fx.name, fx.name
for rate in (44100, 48000, 96000):
    t = np.arange(4101) / rate
    dry = np.stack((np.sin(220 * 2 * np.pi * t), np.cos(330 * 2 * np.pi * t))).astype(np.float32) * 0.1
    for size in (64, 512, 2048):
        wet = fx.process(dry.copy(), rate, buffer_size=size, reset=True)
        np.testing.assert_allclose(wet, dry, rtol=0, atol=1e-6)
print("Vocal Tune VST3 loaded, 9 unarmed dry-path checks passed")
