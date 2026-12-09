import pathlib,os,json,sys
from pedalboard import load_plugin
p=load_plugin(sys.argv[1],initialization_timeout=30)
roots=[pathlib.Path(os.environ[k]) for k in ("APPDATA","LOCALAPPDATA","PROGRAMDATA","USERPROFILE") if k in os.environ]
found=[]
for root in roots:
 for folder in (root/"FabFilter",root/"Documents"/"FabFilter",root/"Documents"/"FabFilter"/"Presets"):
  if folder.exists():
   for f in folder.rglob("*"):
    if f.is_file() and f.suffix.lower() in (".ffp",".vstpreset") and "pro-g" in str(f).lower():
     found.append({"name":f.stem,"extension":f.suffix,"bytes":f.stat().st_size})
out=pathlib.Path("gate-results")
report={"files":found,"host_preset_api":[k for k in dir(p) if "preset" in k.lower() or "program" in k.lower()],"mapping":{"threshold":"threshold_db","range":"range_db","ratio":"ratio","attack":"attack_ms","hold":"hold_ms","release":"release_ms","high_pass_frequency":"highpass_hz","low_pass_frequency":"lowpass_hz"}}
(out/"preset-inventory.json").write_text(json.dumps(report,indent=2))
print("PRESET INVENTORY",json.dumps(report),flush=True)
