import hashlib, html, json, os, pathlib, re, tempfile, urllib.request, time
import numpy as np
import soundfile as sf
from pedalboard import load_plugin

out = pathlib.Path("vocal-tune-results")
out.mkdir(exist_ok=True)
report = {"reference": "Melodyne", "license_verified": False, "edit_verified": False}
try:
    with tempfile.TemporaryDirectory() as tmp:
        page = urllib.request.urlopen("https://www.mediafire.com/file/zhweakhw7i0vzks/Melodyne.vst3/file", timeout=60).read().decode()
        tag = next(t for t in re.findall(r"<a\b[^>]*>", page, re.I) if re.search(r'id=["\']downloadButton["\']', t))
        url = html.unescape(re.search(r'href=["\']([^"\']+)', tag).group(1))
        if not url.startswith("https://"): raise ValueError("Expected HTTPS download")
        path = pathlib.Path(tmp) / "Melodyne.vst3"
        with urllib.request.urlopen(url, timeout=120) as response, path.open("wb") as f:
            import shutil
            shutil.copyfileobj(response, f)
        report.update(size=path.stat().st_size, sha256=hashlib.file_digest(path.open("rb"), "sha256").hexdigest(), original_hash_verified=False)
        import struct
        with path.open("rb") as binary:
            head = binary.read(64)
            report["magic"] = head[:8].hex()
            if head[:2] != b"MZ": raise ValueError("Downloaded file is not a Windows PE binary")
            binary.seek(struct.unpack_from("<I",head,60)[0])
            pe = binary.read(24)
            if pe[:4] != bytes([80, 69, 0, 0]): raise ValueError("Invalid PE signature")
            report["machine"] = hex(struct.unpack_from("<H",pe,4)[0])
            if report["machine"] != "0x8664": raise ValueError("Not Windows x64")
        import subprocess
        diagnostic = subprocess.run(["powershell","-NoProfile","-Command","Get-Item -LiteralPath $env:MELODYNE_PROBE | Select-Object -ExpandProperty VersionInfo | ConvertTo-Json -Compress"],env={**os.environ,"MELODYNE_PROBE":str(path)},capture_output=True,text=True)
        report["version_info"] = diagnostic.stdout
        print(json.dumps(report),flush=True)
        plugin = load_plugin(str(path), initialization_timeout=30)
        report.update(name=plugin.name, plugin_type=type(plugin).__name__, parameters=list(plugin.parameters), loaded=True, cases=[])
        for sr in (44100, 48000):
            t = np.arange(sr*3)/sr
            x = (.15*np.sin(2*np.pi*220*t)).astype(np.float32)
            for block in (128,512):
                start=time.perf_counter()
                y=plugin.process(np.stack([x,x]), sr, buffer_size=block, reset=True)
                finite=bool(np.isfinite(y).all())
                report["cases"].append(dict(sr=sr,block=block,seconds=time.perf_counter()-start,finite=finite,peak=float(np.max(np.abs(y))),changed=bool(y.shape != (2,len(x)) or not np.allclose(y,np.stack([x,x])))))
                if not finite: raise ValueError("Nonfinite output")
                sf.write(out/f"reference-{sr}-{block}.wav",y.T,sr,subtype="FLOAT")
        del plugin
except Exception as exc:
    report["error"]=repr(exc)
    raise
finally:
    (out/"reference.json").write_text(json.dumps(report,indent=2))
