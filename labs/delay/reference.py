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
    p=load_plugin(str(path),initialization_timeout=30)
    info["name"]=p.name
    info["parameters"]={k:{"raw":float(v.raw_value),"display":str(v)} for k,v in p.parameters.items()}
    (out/"reference-parameters.json").write_text(json.dumps(info,indent=2))
    print(json.dumps(info,indent=2),flush=True)
    del p
