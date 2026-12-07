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
 for w1,w2,w3,w4 in [(0.25,0.20,0.25,0.30)]+[(a,b,c,round(1-a-b-c,6)) for a in (0.23,0.25,0.27,0.29) for b in (0.18,0.20,0.22,0.24) for c in (0.20,0.25,0.30)]:
  fast,early,mid,slow,mem=0.008,0.030,0.120,0.875,0.16
  candidate=h.replace(needle,f"{{{fast}, {early}, {mid}, {slow}}}").replace("1.0 + 0.16 * memS",f"1.0 + {mem} * memS")
  assert candidate.count("{0.25, 0.20, 0.25, 0.30}")==1
  candidate=candidate.replace("{0.25, 0.20, 0.25, 0.30}",f"{{{w1}, {w2}, {w3}, {w4}}}")
  (p/"core.h").write_text(candidate)
  subprocess.run(["g++","-std=c++17","-O2",str(p/"probe.cpp"),"-o",str(p/"probe")],check=True)
  output=subprocess.check_output([str(p/"probe")],text=True)
  values=list(map(float,re.findall(r"elapsed_ms=([0-9.]+)",output)))
  assert len(values)==len(targets)==6
  errors=[abs(a-b) for a,b in zip(values,targets)]
  rows.append(dict(weights=[w1,w2,w3,w4],fast=fast,early=early,mid=mid,slow=slow,memory=mem,values=values,errors=errors,relative_mean=sum(e/t for e,t in zip(errors,targets))/6))
report=dict(targets=targets,baseline=rows[0],best=min((x for x in rows if max(e/t for e,t in zip(x["errors"],targets))<=max(e/t for e,t in zip(rows[0]["errors"],targets))),key=lambda x:x["relative_mean"]),candidates=rows,scope="exploratory recovery; no production changes")
print(json.dumps(report,indent=2))
pathlib.Path("stage201-sweep.json").write_text(json.dumps(report,indent=2))
