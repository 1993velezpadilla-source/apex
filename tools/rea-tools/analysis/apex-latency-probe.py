import numpy as np, soundfile as sf, subprocess, pathlib
tmp = pathlib.Path(r"C:\Users\1993v\AppData\Local\Temp\opencode\apex-lat-probe")
tmp.mkdir(exist_ok=True)
dry = tmp / "impulse-48000.wav"
y = np.zeros((48000, 2), dtype=np.float32)
y[0, :] = 0.5
sf.write(dry, y, 48000, subtype="FLOAT")
outdir = tmp / "render-impulse"
if outdir.exists():
    import shutil; shutil.rmtree(outdir)
r = subprocess.run([
    r"C:\Users\1993v\OneDrive\Desktop\vst ports\la2a\apex\work\stage181-kit\opto-audition.exe",
    str(dry), str(outdir), "25", "14.5"
], capture_output=True, text=True)
print("render_exit", r.returncode, r.stdout.strip(), r.stderr.strip())
for name in ("integrated.wav", "full.wav"):
    p = outdir / name
    print(name, "exists", p.exists(), "size", p.stat().st_size if p.exists() else None)
    if p.exists():
        w, sr = sf.read(p, dtype="float32", always_2d=True)
        print(" shape", w.shape, "sr", sr, "peak", float(np.max(np.abs(w))))
        idx = np.where(np.abs(w[:, 0]) > 1e-5)[0]
        print(" first_nonzero", int(idx[0]) if len(idx) else None, "argmax", int(np.argmax(np.abs(w[:, 0]))))
        print(" head", w[:8, 0].tolist())
