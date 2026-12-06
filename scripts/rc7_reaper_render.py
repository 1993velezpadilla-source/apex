"""Real REAPER offline render qualification; no APEX timing comparison yet."""
import sys, pathlib, wave, math, struct, subprocess, time, json, base64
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
    p=subprocess.run([str(exe),"-newinst","-nosplash","-renderproject",str(project)],cwd=exe.parent,timeout=90,capture_output=True)
    elapsed=time.perf_counter()-start
    if p.returncode: raise RuntimeError(f"REAPER exit {p.returncode}")
    if not out.exists(): raise RuntimeError(f"No render output: {list(folder.iterdir())}")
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
