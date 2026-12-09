import os, pathlib, tempfile, urllib.request, re, html, json, hashlib
from pedalboard import load_plugin
url="https://www.mediafire.com/file/ojyvfcms6zn35v1/FabFilter_Timeless_3.vst3/file"
def get(url):
    return urllib.request.urlopen(urllib.request.Request(url,headers={"User-Agent":"Mozilla/5.0"}),timeout=90)
out=pathlib.Path("delay-results");out.mkdir(exist_ok=True)
with tempfile.TemporaryDirectory(prefix="timeless-reference-",dir=os.environ.get("RUNNER_TEMP")) as tmp:
    page=get(url).read().decode("utf-8","replace")
    tag=next((t for t in re.findall(r"<a\b[^>]*>",page,re.I) if re.search(r'id=["\']downloadButton["\']',t,re.I)),None)
    if not tag: raise RuntimeError("MediaFire download button unavailable")
    link=html.unescape(re.search(r'href=["\']([^"\']+)',tag,re.I).group(1))
    if not link.startswith("https://") or ".mediafire.com/" not in link: raise RuntimeError("Unexpected download URL")
    path=pathlib.Path(tmp)/"FabFilter Timeless 3.vst3"
    with get(link) as response:
        data=response.read(150*1024*1024+1)
    if len(data)>150*1024*1024 or data[:2]!=b"MZ": raise RuntimeError("Expected Windows PE VST3 binary")
    path.write_bytes(data)
    info={"bytes":len(data),"sha256":hashlib.sha256(data).hexdigest()}
    (out/"reference-download.json").write_text(json.dumps(info,indent=2))
    import subprocess, sys
    subprocess.run([sys.executable, "-c", "import pathlib,json,sys\nfrom pedalboard import load_plugin\npath=pathlib.Path(sys.argv[1]);out=pathlib.Path('delay-results');info=json.loads((out/'reference-download.json').read_text())\np=load_plugin(str(path),initialization_timeout=30)\ninfo[\"name\"]=p.name\ninfo[\"parameters\"]={k:{\"raw\":float(v.raw_value),\"display\":str(v)} for k,v in p.parameters.items()}\n(out/\"reference-parameters.json\").write_text(json.dumps(info,indent=2))\nprint(json.dumps(info,indent=2),flush=True)\ndel p\n\nimport numpy as np, soundfile as sf, time\np=load_plugin(str(path),initialization_timeout=30)\nrows=[]\nfor sr in (44100,48000):\n for block in (128,512):\n  for kind in ('impulse','silence','tone'):\n   x=np.zeros((2,sr*4),np.float32)\n   if kind=='impulse': x[:,0]=0.25\n   if kind=='tone': x[:,:sr]=0.25*np.sin(2*np.pi*440*np.arange(sr)/sr)\n   t=time.perf_counter();y=p(x,sr,buffer_size=block,reset=True);elapsed=time.perf_counter()-t\n   assert np.isfinite(y).all()\n   rows.append(dict(sr=sr,block=block,kind=kind,peak=float(np.max(np.abs(y))),rms=float(np.sqrt(np.mean(y*y))),seconds=elapsed,realtime=4/elapsed))\n   sf.write(out/f'Timeless-{sr}-{block}-{kind}.wav',y.T,sr,subtype='FLOAT')\n(out/'timeless-baseline.json').write_text(json.dumps({'settings':'factory defaults, not matched','cases':rows},indent=2))\n", str(path)],check=True)
