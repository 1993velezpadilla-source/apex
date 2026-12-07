import pathlib, subprocess, tempfile, statistics, json
root=pathlib.Path(__file__).resolve().parents[2]
header=root/"My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h"
source=(root/"research/la2a-silver/stage199_probe.cpp").read_text()
ref=json.loads((root/"research/rea-tools/evidence/comparison/comparison.json").read_text())
original=header.read_text()
needle="0.08 * (1.0 - 0.999 * smooth"
original=original.replace("0.08 * (1.0 - 0.9915 * smooth",needle)
assert original.count(needle)==1
results=[]
with tempfile.TemporaryDirectory() as d:
    p=pathlib.Path(d)
    (p/"probe.cpp").write_text(source.replace('../../My DAW/DAW_Core/Source/CompressorCore/ApexOptoLevelerCore.h','core.h'))
    for v in [0.989,0.990,0.991,0.9915,0.992,0.9925,0.993,0.9935,0.994,0.995,0.999]:
        (p/"core.h").write_text(original.replace(needle,f"0.08 * (1.0 - {v} * smooth"))
        subprocess.run(["g++","-std=c++17","-O2",str(p/"probe.cpp"),"-o",str(p/"probe")],check=True)
        rows=[]
        for line in subprocess.check_output([str(p/"probe")],text=True).splitlines():
            level,gain,h2,h3=map(float,line.split(","))
            target=ref["cases"][f"harmonic{int(level)}"]["rows"][0]
            rows.append(dict(level=level,gain=gain,h2=h2,h3=h3,h2_error=abs(h2-target["silver_h2_dbc"]),h3_error=abs(h3-target["silver_h3_dbc"])))
        results.append(dict(coefficient=v,rows=rows,h2_max=max(x["h2_error"] for x in rows),h3_max=max(x["h3_error"] for x in rows)))
baseline=next(x for x in results if x["coefficient"]==0.999)
eligible=[x for x in results if x["h3_max"]<=baseline["h3_max"]+0.05 and max(abs(a["gain"]-b["gain"]) for a,b in zip(x["rows"],baseline["rows"]))<=0.05]
best=min(eligible,key=lambda x:x["h2_max"])
report=dict(baseline=baseline,best=best,all=results,scope="exploratory harmonic sweep; no production change")
print(json.dumps(report,indent=2))
pathlib.Path("stage199-sweep.json").write_text(json.dumps(report,indent=2))
