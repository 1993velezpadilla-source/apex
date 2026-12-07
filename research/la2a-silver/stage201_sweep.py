import pathlib, subprocess, tempfile, re, json
root=pathlib.Path(__file__).resolve().parents[2]
h=(root/"My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h").read_text()
s=(root/"research/la2a-silver/stage200_dynamics.cpp").read_text().replace("../../My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h","core.h")
ref=json.loads((root/"research/rea-tools/evidence/comparison/comparison.json").read_text())
targets=[c["silver_elapsed_ms"] for k in ("recovery-1s","recovery-10s") for t in ref["cases"][k]["transitions"] if t["id"]=="release" for c in t["crossings"] if c["fraction"]>=0.5]
needle="{0.008, 0.030, 0.120, 0.875}"
assert h.count(needle)==1
rows=[]
with tempfile.TemporaryDirectory() as d:
 p=pathlib.Path(d); (p/"probe.cpp").write_text(s)
 for mid,slow,mem in [(0.120,0.875,0.16),(0.110,0.900,0.13),(0.110,0.900,0.16),(0.115,0.900,0.13),(0.115,0.900,0.16),(0.110,0.890,0.15),(0.115,0.890,0.15),(0.120,0.900,0.14)]:
  candidate=h.replace(needle,f"{{0.008, 0.030, {mid}, {slow}}}").replace("1.0 + 0.16 * memS",f"1.0 + {mem} * memS")
  (p/"core.h").write_text(candidate)
  subprocess.run(["g++","-std=c++17","-O2",str(p/"probe.cpp"),"-o",str(p/"probe")],check=True)
  output=subprocess.check_output([str(p/"probe")],text=True)
  values=list(map(float,re.findall(r"elapsed_ms=([0-9.]+)",output)))
  assert len(values)==len(targets)==6
  errors=[abs(a-b) for a,b in zip(values,targets)]
  rows.append(dict(mid=mid,slow=slow,memory=mem,values=values,errors=errors,relative_mean=sum(e/t for e,t in zip(errors,targets))/6))
report=dict(targets=targets,baseline=rows[0],best=min(rows,key=lambda x:x["relative_mean"]),candidates=rows,scope="exploratory recovery; no production changes")
print(json.dumps(report,indent=2))
pathlib.Path("stage201-sweep.json").write_text(json.dumps(report,indent=2))
