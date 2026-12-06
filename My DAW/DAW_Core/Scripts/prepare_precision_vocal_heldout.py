"""Vocadito v3, CC BY 4.0, Bittner et al., DOI 10.5281/zenodo.5578807."""
import sys, pathlib, urllib.request, hashlib, zipfile, io, json, math
import numpy as np
import soundfile as sf
from scipy.signal import resample_poly
out=pathlib.Path(sys.argv[1]); out.mkdir(parents=True,exist_ok=True)
url="https://zenodo.org/records/5578807/files/vocadito.zip?download=1"
cache=out.parent/"vocadito-v3.zip"
if not cache.exists():
    with urllib.request.urlopen(urllib.request.Request(url,headers={"User-Agent":"APEX-Vocal-Research/1.0"}),timeout=120) as r:
        data=r.read(70_000_000)
    if hashlib.md5(data).hexdigest()!="dea40fd18f14d899643c4ba221b33a46": raise ValueError("Dataset checksum mismatch")
    cache.write_bytes(data)
data=cache.read_bytes()
assert hashlib.md5(data).hexdigest()=="dea40fd18f14d899643c4ba221b33a46"
manifest=[]
with zipfile.ZipFile(io.BytesIO(data)) as z:
    files=sorted(n for n in z.namelist() if n.lower().endswith(".wav") and "__MACOSX" not in n)
    assert len(files)==40, files
    for i,index in enumerate(range(1,40,5)):
        name=f"voice{i+1:02d}"
        x,sr=sf.read(io.BytesIO(z.read(files[index])),dtype="float64",always_2d=True)
        assert x.shape[1]==1 and np.isfinite(x).all()
        x=x[:sr*12]; g=math.gcd(sr,48000)
        x=resample_poly(x,48000//g,sr//g,axis=0)
        assert np.max(np.abs(x))>1e-5
        x=x*(10**(-3/20)/np.max(np.abs(x)))
        x=np.pad(np.repeat(x,2,axis=1),((48000,48000),(0,0))).astype("<f4")
        sf.write(out/(name+".wav"),x,48000,subtype="FLOAT")
        manifest.append(dict(name=name,source=files[index],frames=len(x),pcm_sha256=hashlib.sha256(x.tobytes()).hexdigest(),license="CC BY 4.0",authors="Rachel Bittner, Katherine Pasalo, Juan Jose Bosch, Gabriel Meseguer Brocal, David Rubinstein",doi="10.5281/zenodo.5578807",preparation="first 12s, resample 48k, peak -3 dBFS, mono duplicated, 1s silence each end"))
(out/"manifest.json").write_text(json.dumps(manifest,indent=2),encoding="utf-8")
print("VOCAL_HELDOUT_FIXTURES_COMPLETE",len(manifest),flush=True)
