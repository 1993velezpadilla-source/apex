import pathlib,os,json,sys
from pedalboard import load_plugin
p=load_plugin(sys.argv[1],initialization_timeout=30)
roots=[pathlib.Path(os.environ[k]) for k in ("APPDATA","LOCALAPPDATA","PROGRAMDATA","USERPROFILE") if k in os.environ]
found=[]
seen=set()
samples=[]
compatible=[]
excluded=[]
for root in roots:
 for folder in (root/"FabFilter",root/"Documents"/"FabFilter",root/"Documents"/"FabFilter"/"Presets"):
  if folder.exists():
   for f in folder.rglob("*"):
    if f.is_file() and f.suffix.lower() in (".ffp",".vstpreset") and "pro-g" in str(f).lower():
     if f.stem in seen: continue
     seen.add(f.stem)
     found.append({"name":f.stem,"extension":f.suffix,"bytes":f.stat().st_size})
     import struct,re
     b=f.read_bytes()
     if len(b)==148 and b[:4]==b"FPGr":
      v=struct.unpack("<34f",b[12:])
      # Only classic, hard-knee, linked normal input, no lookahead or mix changes.
      if any(abs(v[i])>1e-5 for i in (5,9,10,11,12,13,14,15,16,18,19,20,21,23,24,25,26,27,28,29,30,31,32)) or abs(v[22]+1)>1e-5:
       excluded.append(f.stem)
      else:
       try:
        for k,i in {"ratio":2,"range":4,"attack":6,"release":7,"hold":8,"low_pass_frequency":17,"high_pass_frequency":18}.items():
         p.parameters[k].raw_value=v[i]
        def num(k):
         desc=str(p.parameters[k])
         m=re.search(r'value="?(-?[0-9.]+)\s*([^" ]*)',desc.split("raw_value=")[1].split(" value=",1)[1].join(["value=",""]) if False else desc.split(" raw_value=")[1].split(" value=",1)[1].join(["value=",""]))
         if not m: raise ValueError(desc)
         return float(m[1])*(1000 if m[2]=="sec" else 1)
        compatible.append(dict(name=f.stem,threshold=v[0],ratio=num("ratio"),range=num("range"),attack=num("attack"),release=num("release"),hold=num("hold"),hp=max(20,num("high_pass_frequency")),lp=min(20000,num("low_pass_frequency"))))
       except Exception as e: excluded.append(f.stem+": "+str(e))
     if len(samples)<3:
      import struct
      b=f.read_bytes()
      samples.append({"name":f.stem,"header":b[:16].hex(),"float_le":[round(v,7) if abs(v)<1e10 else None for v in struct.unpack("<"+"f"*((len(b)-8)//4),b[8:8+((len(b)-8)//4)*4])]})

out=pathlib.Path("gate-results")
report={"files":found,"compatible":compatible,"excluded":excluded,"format_probe":samples,"host_preset_api":[k for k in dir(p) if "preset" in k.lower() or "program" in k.lower()],"mapping":{"threshold":"threshold_db","range":"range_db","ratio":"ratio","attack":"attack_ms","hold":"hold_ms","release":"release_ms","high_pass_frequency":"highpass_hz","low_pass_frequency":"lowpass_hz"}}
(out/"preset-inventory.json").write_text(json.dumps(report,indent=2))
print("PRESET INVENTORY",json.dumps(report),flush=True)
