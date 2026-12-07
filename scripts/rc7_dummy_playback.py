"""Windows REAPER Dummy Audio playback qualification. Fail closed on unknown UI."""
import csv, json, math, pathlib, shutil, struct, subprocess, sys, time, wave, ctypes
from ctypes import wintypes
user32=ctypes.WinDLL('user32',use_last_error=True)
user32.SendMessageW.argtypes=[wintypes.HWND,wintypes.UINT,wintypes.WPARAM,wintypes.LPARAM]
user32.SendMessageW.restype=ctypes.c_ssize_t
import psutil
from pywinauto import Desktop
from rc7_matched_apex import snapshot as process_snapshot
import hashlib, os
if 'rc7-8-matched' in (os.getenv('GITHUB_HEAD_REF','') or os.getenv('GITHUB_REF_NAME','')):
    os.environ['APEX_MATCHED_DRY']='1'
expected_cases=6 if os.getenv('APEX_MATCHED_DRY')=='1' else 12
exe=pathlib.Path(sys.argv[1]).resolve()
root=pathlib.Path(sys.argv[2]).resolve()
root.mkdir(parents=True,exist_ok=True)
for name in ("done.txt","failure.txt","active.tsv","device.tsv"):
    (root/name).unlink(missing_ok=True)
for pattern in ('case-*.tsv','ack-*.txt'):
    for f in root.glob(pattern): f.unlink()
shutil.copyfile(pathlib.Path(__file__).with_name("rc7_dummy_playback.lua"),root/"run.lua")
rate=44100
with wave.open(str(root/"input.wav"),"wb") as w:
    w.setparams((1,2,rate,rate*12,"NONE","not compressed"))
    w.writeframes(b"".join(struct.pack("<h",round(100*math.sin(2*math.pi*440*i/rate))) for i in range(rate*12)))
print('WAV SHA256',hashlib.sha256((root/'input.wav').read_bytes()).hexdigest(),flush=True)
p=subprocess.Popen([str(exe),"-newinst","-nosplash","-new"],cwd=exe.parent)
proc=psutil.Process(p.pid)
desk=Desktop(backend="win32")
seen=set()
configured=False
def label(w): return w.window_text().replace("&","").strip().lower()
def windows(): return desk.windows(process=p.pid,visible_only=True)
def button(children,name):
    matches=[c for c in children if c.class_name()=="Button" and c.is_enabled() and label(c)==name]
    return matches[0] if len(matches)==1 else None
def configure():
    global configured
    for win in windows():
        title=win.window_text()
        children=win.descendants()
        key=(title,tuple((c.class_name(),c.control_id(),c.window_text()) for c in children))
        if key not in seen:
            seen.add(key)
            print("WINDOW",repr(key)[:12000],flush=True)
        text=" ".join(c.window_text() for c in children if c.class_name()=="Static")
        if title=="Portable installation" and "scan system VST/CLAP/LV2 paths" in text:
            b=button(children,"yes")
            if b: b.click()
        elif title=="REAPER" and "You have not yet selected an audio device" in text:
            b=button(children,"yes")
            if b: b.click()
        elif "preferences" in title.lower():
            combos=[c for c in children if c.class_name()=="ComboBox" and c.control_id()==1000 and any("dummy audio" in s.lower() for s in c.item_texts())]
            if len(combos)!=1: continue
            combo=combos[0]
            option=next(s for s in combo.item_texts() if "dummy audio" in s.lower())
            combo.select(option)
            if combo.selected_text()!=option: raise RuntimeError('Dummy selection not reflected in combo')
            # Notify the actual parent dialog of selection; CB_SETCURSEL alone does not send CBN_SELCHANGE.
            user32.SendMessageW(combo.parent().handle,0x0111,(1<<16)|combo.control_id(),combo.handle)
            time.sleep(.75)
            children=win.descendants()
            print('DUMMY CONTROLS',[(c.class_name(),c.control_id(),c.window_text()) for c in children],flush=True)
            for ident,value in ((1007,"44100"),(1009,"512")):
                edits=[c for c in children if c.class_name()=="Edit" and c.control_id()==ident and c.is_visible()]
                if len(edits)!=1: raise RuntimeError(f"Ambiguous dummy setting {ident}")
                edits[0].set_edit_text(value)
                if edits[0].window_text()!=value: raise RuntimeError(f'Edit {ident} readback mismatch')
            apply=button(children,'apply')
            if apply: apply.click(); time.sleep(.75)
            b=button(win.descendants(),"ok")
            if not b: raise RuntimeError("No unique preferences OK")
            b.click()
            print('Dummy preferences applied; native API confirmation pending',flush=True)
            configured=True
            return
try:
    until=time.monotonic()+90
    while time.monotonic()<until and not configured:
        if p.poll() is not None: raise RuntimeError("REAPER exited during startup")
        configure()
        time.sleep(.25)
    if not configured: raise RuntimeError("Dummy Audio preferences not configured")
    time.sleep(1)
    launcher=subprocess.Popen([str(exe),"-nonewinst",str(root/"run.lua")],cwd=exe.parent)
    start=time.monotonic()
    active=None
    last_completed=0
    baseline=None
    peak_rss=0
    rows=[]
    while time.monotonic()-start<240:
        if (root/"failure.txt").exists():
            device=root/'device.tsv'
            if device.exists(): print('DEVICE RAW',repr(device.read_text()),flush=True)
            raise RuntimeError((root/"failure.txt").read_text())
        if p.poll() is not None: raise RuntimeError("REAPER exited during playback")
        snapshot=process_snapshot(proc)
        if (root/"active.tsv").exists():
            try: case=int((root/"active.tsv").read_text().split("\t")[0])
            except (ValueError,OSError): case=None
            if case is not None and case>last_completed and case!=active and (active is None or (root/f"case-{active}.tsv").exists()):
                if active is not None:
                    raise RuntimeError("Lost completed case before metrics collection")
                active=case; baseline=snapshot; peak_rss=snapshot[2]
        if active is not None:
            peak_rss=max(peak_rss,snapshot[2])
            result=root/f"case-{active}.tsv"
            if result.exists():
                i,n,fx,dt,advance,peak=map(float,result.read_text().split("\t"))
                span=snapshot[0]-baseline[0]
                if span<5: raise RuntimeError("Insufficient CPU sampling interval")
                row=dict(case=int(i),tracks=int(n),fx=int(fx),wall_seconds=dt,transport_seconds=advance,speed=advance/dt,master_peak=peak,cpu_one_core_pct=100*(snapshot[1]-baseline[1])/span,peak_rss_bytes=peak_rss,cpu_sample_seconds=span,process_cycles=snapshot[3]-baseline[3])
                rows.append(row); print(json.dumps(row),flush=True)
                with (root/"matrix-verified.csv").open("w",newline="") as f:
                    writer=csv.DictWriter(f,fieldnames=row.keys());writer.writeheader();writer.writerows(rows)
                last_completed=active
                (root/f'ack-{active}.txt').write_text('OK')
                active=None
        if (root/"done.txt").exists():
            if len(rows)!=expected_cases: raise RuntimeError(f"Missing rows: {len(rows)}")
            print("REAPER DUMMY PLAYBACK PASS", (root/"device.tsv").read_text(),flush=True)
            break
        time.sleep(.1)
    else: raise RuntimeError("Playback deadline exceeded")
finally:
    if p.poll() is None:
        p.terminate()
        try: p.wait(timeout=10)
        except subprocess.TimeoutExpired: p.kill()
