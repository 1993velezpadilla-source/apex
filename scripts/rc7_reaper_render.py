"""Real REAPER offline render qualification; no APEX timing comparison yet."""
import sys, pathlib, wave, math, struct, subprocess, time, json, base64, ctypes
from ctypes import wintypes
user32=ctypes.windll.user32
ENUM=ctypes.WINFUNCTYPE(wintypes.BOOL,wintypes.HWND,wintypes.LPARAM)
def windows_for(pid):
    result=[]
    @ENUM
    def visit(hwnd, _):
        owner=wintypes.DWORD()
        user32.GetWindowThreadProcessId(hwnd,ctypes.byref(owner))
        if owner.value==pid and user32.IsWindowVisible(hwnd):
            title=ctypes.create_unicode_buffer(1024)
            user32.GetWindowTextW(hwnd,title,1024)
            children=[]
            @ENUM
            def child(h, _):
                label=ctypes.create_unicode_buffer(1024)
                cls=ctypes.create_unicode_buffer(128)
                user32.GetWindowTextW(h,label,1024)
                user32.GetClassNameW(h,cls,128)
                children.append((int(h),cls.value,label.value,user32.IsWindowEnabled(h)))
                return True
            user32.EnumChildWindows(hwnd,child,0)
            result.append((int(hwnd),title.value,children))
        return True
    user32.EnumWindows(visit,0)
    return result
exe=pathlib.Path(sys.argv[1]).resolve()
root=pathlib.Path(sys.argv[2]).resolve()
root.mkdir(parents=True,exist_ok=True)
report=[]
def run_case(rate, tracks):
    folder=root/f"{rate}-{tracks}"
    folder.mkdir(exist_ok=True)
    frames=rate*2
    src=folder/"input.wav"
    samples=[round(100*math.sin(2*math.pi*997*i/rate))+round(40*math.sin(2*math.pi*211*i/rate)) for i in range(frames)]
    with wave.open(str(src),"wb") as w:
        w.setparams((1,2,rate,frames,"NONE","not compressed"))
        w.writeframes(struct.pack("<"+"h"*frames,*samples))
    # Standard REAPER project format, explicit stereo PCM output and time selection.
    out=folder/"mix.wav"
    fmt=base64.b64encode(b"evaw"+bytes([16,0,0,0])).decode()
    lines=['<REAPER_PROJECT 0.1 "7.86" 0','  RIPPLE 0','  SAMPLERATE %d 1 0'%rate,
        '  TEMPO 120 4 4','  MASTER_VOLUME 1 0 -1 -1 1',
        '  RENDER_FILE "'+out.as_posix()+'"','  RENDER_PATTERN ""','  RENDER_FMT 0 2 '+str(rate),
        '  RENDER_RANGE 0 0 2 0 1000','  RENDER_RESAMPLE 3 0 1',
        '  <RENDER_CFG', '    '+fmt,'  >']
    for i in range(tracks):
        lines += ['  <TRACK','    NAME "Track %d"'%i,'    VOLPAN 1 0 -1 -1 1','    MAINSEND 1 0',
          '    <ITEM','      POSITION 0','      LENGTH 2','      LOOP 0','      FADEIN 0 0 0 0 0 0','      FADEOUT 0 0 0 0 0 0',
          '      <TAKE','        NAME "input"','        VOLPAN 1 0 1 -1','        SOFFS 0','        PLAYRATE 1 1 0 -1 0 0.0025',
          '        CHANMODE 0','        <SOURCE WAVE','          FILE "'+src.as_posix()+'"','        >','      >','    >','  >']
    lines+=['>']
    project=folder/"session.rpp"
    project.write_text("\n".join(lines)+"\n",encoding="utf-8")
    if out.exists(): out.unlink()
    start=time.perf_counter()
    p=subprocess.Popen([str(exe),"-newinst","-nosplash","-renderproject",str(project)],cwd=exe.parent,stdout=subprocess.DEVNULL,stderr=subprocess.DEVNULL)
    expected_bytes=frames*4
    stable=0
    last_size=-1
    seen=set()
    confirmed=False
    device_declined=False
    try:
        while time.perf_counter()-start<90:
            for hwnd,title,children in windows_for(p.pid):
                key=(title,str(children))
                if key not in seen:
                    seen.add(key)
                    print(json.dumps(dict(window=title,controls=children)),flush=True)
                if title.strip().casefold()=="portable installation" and not confirmed:
                    buttons=[h for h,cls,label,enabled in children if cls.casefold()=="button" and enabled and label.replace("&","").strip().casefold() in ("yes","ok","continue")]
                    if len(buttons)==1:
                        user32.PostMessageW(buttons[0],0x00F5,0,0)
                        confirmed=True
                        print("Acknowledged exact portable installation dialog",flush=True)
                if title.strip().casefold()=="reaper" and not device_declined and any(cls.casefold()=="static" and "You have not yet selected an audio device." in label and "Would you like to select your audio device driver now" in label for _,cls,label,_ in children):
                    buttons=[h for h,cls,label,enabled in children if cls.casefold()=="button" and enabled and label.replace("&","").strip().casefold()=="no"]
                    if len(buttons)==1:
                        if not user32.PostMessageW(buttons[0],0x00F5,0,0):
                            raise RuntimeError("Could not post exact device dialog response")
                        device_declined=True
                        print("Declined optional physical audio device selection for offline render",flush=True)
            if out.exists():
                size=out.stat().st_size
                try:
                    with wave.open(str(out),"rb") as w:
                        ready=(w.getnframes()==frames and w.getnchannels()==2 and w.getsampwidth()==2 and w.getframerate()==rate and len(w.readframes(frames))==expected_bytes)
                except (OSError,EOFError,wave.Error):
                    ready=False
                stable=stable+1 if ready and size==last_size else 0
                last_size=size
                if stable>=3: break
            if p.poll() is not None and p.returncode!=0:
                raise RuntimeError(f"REAPER exit {p.returncode}")
            time.sleep(.25)
        else:
            diagnostic=subprocess.run(["tasklist","/v","/fi",f"PID eq {p.pid}"],capture_output=True,text=True,timeout=10)
            details=dict(rate=rate,tracks=tracks,returncode=p.poll(),files=[(str(q),q.stat().st_size) for q in folder.rglob("*") if q.is_file()],windows=diagnostic.stdout)
            (root/"timeout.json").write_text(json.dumps(details,indent=2))
            print(json.dumps(details),flush=True)
            raise RuntimeError("No complete stable WAV after 90 seconds")
        elapsed=time.perf_counter()-start
    finally:
        if p.poll() is None:
            p.terminate()
            try: p.wait(timeout=10)
            except subprocess.TimeoutExpired:
                p.kill()
                p.wait()

    with wave.open(str(out),"rb") as w:
        assert (w.getnchannels(),w.getsampwidth(),w.getframerate(),w.getnframes())==(2,2,rate,frames),w.getparams()
        actual=struct.unpack("<"+"h"*(frames*2),w.readframes(frames))
    expected=[s*tracks for s in samples]
    error=max(abs(actual[i*2+c]-expected[i]) for i in range(frames) for c in range(2))
    rms=math.sqrt(sum(v*v for v in actual)/len(actual))
    row=dict(rate=rate,tracks=tracks,frames=frames,wall_seconds=elapsed,pcm_max_lsb=error,rms=rms)
    report.append(row)
    (root/"results.json").write_text(json.dumps(report,indent=2))
    print(json.dumps(row),flush=True)
    if error>2 or rms==0: raise RuntimeError("PCM mismatch or silence")
for rate in (44100,48000):
    for tracks in (1,8,32,64,128):
        run_case(rate,tracks)
print("REAPER REAL WAV RENDER PASS; elapsed includes process startup; no APEX comparison")
