"""Numerical probe for the disposable Android QA runner. Snapshots stay in memory."""
import array
import math
import os
from pathlib import Path
import re
import shutil
import subprocess
import tempfile
import time


def _integer(text, pattern):
    m = re.search(pattern, text, re.M)
    return int(m[1]) if m else None


def _cpu(text):
    # Per-PID ticks 14+15, start time 22, total CPU ticks exclude guest duplicates.
    p = re.search(r"^\d+ \(.*\) (.+)$", text, re.M)
    total = re.search(r"^cpu\s+(\d+(?: +\d+){3,})", text, re.M)
    if not p:
        return None
    row = p[1].split()
    if len(row) < 20 or not all(row[i].isdigit() for i in (11,12,19)):
        return None
    ticks = sum(map(int, total[1].split()[:8])) if total else None
    cpus = len(re.findall(r"^cpu\d+\s", text, re.M))
    u = re.search(r"^(\d+\.\d+) \d+\.\d+\s*$", text, re.M)
    hz = _integer(text, r"^hz=(\d+)$")
    return int(row[19]), int(row[11])+int(row[12]), ticks, cpus, float(u[1]) if u else None, hz


def _tracks(text, pid):
    """Only accept matching active AudioFlinger client tracks and named columns."""
    current = None
    tracks = {}
    for line in text.splitlines():
        if re.search(r'\bClient\b', line) and 'Active' in line and 'Id' in line:
            current = line
            continue
        if current is None:
            continue
        if not line.strip() or re.search(r'^\s*(?:Input|Output|Record|Mixer|Playback) thread', line, re.I):
            current = None
            continue
        # Use header end positions for right-aligned numeric fields. Refuse
        # nonstandard layouts rather than accidentally returning mixer totals.
        tokens = list(re.finditer(r"\S+", line))
        def field(key):
            header = re.search(r'\b'+key+r'\b', current, re.I)
            if not header:
                return None
            items = [x for x in tokens if abs(x.end() - header.end()) <= 1]
            return items[0][0] if len(items)==1 else None
        if field('Client') != str(pid) or (field("Active") or "").lower() not in ("yes","true","1"):
            continue
        track = field('Id')
        session = field("Session")
        if not track or not track.isdigit() or not session or not session.isdigit():
            continue
        def count(k):
            v = field(k)
            return int(v) if v and v.isdigit() else None
        tracks[(track,session)] = (count("Underruns"),count("FUndCnt"),count("SRate"))
    return tracks


def _log(text):
    pulses, frames, failures = [], [], []
    for line in text.splitlines():
        timestamp = re.match(r"\s*(\d{9,}\.\d+)", line)
        if not timestamp:
            continue
        stamp = float(timestamp[1])
        h = re.search(r"UI heartbeat inputs=\d+ audioCallbacks=(\d+)", line)
        if h:
            pulses.append((stamp, int(h[1])))
        egl = re.search(r"EGL_emulation\s*:\s*app_time_stats: avg=([\d.]+)ms .*?count=(\d+)",line)
        if egl and 0 < float(egl[1]) < 60000 and 0 < int(egl[2]) < 100000:
            frames.append((stamp,float(egl[1]),int(egl[2])))
        if re.search(r"\b(?:underruns?|xruns?)\b",line,re.I):
            failures.append(stamp)
    starts = len(re.findall(r"AAudioStream_requestStart\(s#\d+\) returned 0\b",text))
    return pulses, frames, failures, starts


def snapshot(adb,pid):
    """Read app counters without retaining any private diagnostics in results."""
    pid = str(pid)
    if not pid.isdigit():
        return {}
    def read(*cmd):
        try:
            return adb(*cmd, optional=True, timeout=9) or ""
        except Exception:
            return ""
    ticks = read("shell","cat /proc/"+pid+"/stat /proc/stat /proc/uptime 2>/dev/null; echo hz=$(getconf CLK_TCK 2>/dev/null)")
    gfx = read("shell","dumpsys","gfxinfo",pid)
    tracks = _tracks(read("shell","dumpsys","media.audio_flinger"),pid)
    log = read("logcat","-d","--pid="+pid,"-v","epoch","-s","AAudio:D","AudioTrack:D",
               "AudioStreamTrack:D","OboeAudio:D","APEX_ANDROID_BOOT:I","EGL_emulation:D")
    return dict(t=time.monotonic(),cpu=_cpu(ticks),pid=pid,tracks=tracks,log=_log(log),
                frames=_integer(gfx,r"Total frames rendered:\s*(\d+)"),
                janky=_integer(gfx,r"Janky frames:\s*(\d+)"),
                gfx_epoch=_integer(gfx,r"Stats since:\s*(\d+)"))


def _delta(a,b):
    return b-a if a is not None and b is not None and 0 <= a <= b else None


def summarize(before,after):
    """Aggregate process CPU, hardware-rendered frames and callback deltas."""
    out = dict(callback_count=None, callback_interval_s=None, xrun_count=None,
               cpu_pct_of_one_core=None, cpu_pct_of_device=None,
               gfx_frames=None, gfx_janky_frames=None, gfx_fps=None,
               egl_fps_estimate=None, pid_underrun_log_lines=None,
               audioflinger_underrun_delta=None, audioflinger_fundcnt_delta=None,
               audioflinger_rate_hz=None)
    if not before or not after or before["pid"]!=after["pid"]:
        return out
    elapsed = after["t"]-before["t"]
    if elapsed<=0:
        return out
    out['measurement_s'] = round(elapsed,3)
    a, b = before["cpu"], after["cpu"]
    if a and b and a[0]==b[0]:
        used, total = _delta(a[1],b[1]), _delta(a[2],b[2])
        if used is not None and total and total >= used and a[3]==b[3] and a[3]>0:
            out['cpu_pct_of_device'] = round(100*used/total,2)
            out['cpu_pct_of_one_core'] = round(100*used*a[3]/total,2)
        elif used is not None and a[4] and b[4] and b[4]>a[4] and a[5]==b[5] and a[5]:
            out['cpu_pct_of_one_core'] = round(100*used / ((b[4]-a[4])*a[5]),2)
    if before["gfx_epoch"]==after["gfx_epoch"]:
        n = _delta(before["frames"],after["frames"])
        if n:
            out.update(gfx_frames=n,gfx_fps=round(n/elapsed,2),
                       gfx_janky_frames=_delta(before["janky"],after["janky"]))
    first, last = before["log"], after["log"]
    # Heartbeats and frame windows are asynchronous. Drop the first partial
    # window so it never includes idle activity before our first snapshot.
    beats = [v for v in last[0] if v not in first[0]]
    if len(beats)>1 and beats[-1][0]>beats[0][0]:
        out['callback_count'] = _delta(beats[0][1],beats[-1][1])
        out['callback_interval_s'] = round(beats[-1][0]-beats[0][0],3)
    frames = [v for v in last[1] if v not in first[1]][1:]
    if frames:
        out['egl_fps_estimate']=round(1000*sum(n for _,_,n in frames) /
                                      sum(ms*n for _,ms,n in frames),2)
    out['aaudio_successful_starts_in_log'] = last[3] if last[3] else None
    if beats:
        out['pid_underrun_log_lines']=sum(beats[0][0]<=t<=beats[-1][0] for t in last[2])
    if before["tracks"].keys()==after["tracks"].keys() and len(before["tracks"])==1:
        x, y = next(iter(before["tracks"].values())),next(iter(after["tracks"].values()))
        if x[2]==y[2]:
            out.update(audioflinger_underrun_delta=_delta(x[0],y[0]),
                       audioflinger_fundcnt_delta=_delta(x[1],y[1]),audioflinger_rate_hz=x[2])
    return out


def start_capture(adb):
    """Start a small emulator-side video with system audio under runner temp."""
    base = os.environ.get("RUNNER_TEMP")
    if not base or not os.path.isabs(base) or not shutil.which("ffmpeg"):
        return None
    folder=None
    try:
        folder=tempfile.TemporaryDirectory(prefix="qa-avd-",dir=base)
        path=Path(folder.name)/"out.webm"
        result=adb("emu","screenrecord","start","--size","270x600","--fps","4",
                   "--time-limit","70",str(path),optional=True,timeout=9)
        if result and "KO:" in result:
            folder.cleanup()
            return None
        return folder,path
    except Exception:
        if folder:
            folder.cleanup()
        return None


def _signal(path):
    if not path.is_file() or path.is_symlink() or path.stat().st_size<256:
        return {}
    a=subprocess.run(["ffmpeg","-nostdin","-hide_banner","-v","error","-i",str(path),
                      "-map","0:a:0","-ac","2","-ar","48000","-t","70","-f","s16le","-"],
                     stdout=subprocess.PIPE,stderr=subprocess.DEVNULL,timeout=30)
    if a.returncode or len(a.stdout)<6*192000:
        return {}
    # Both channels combined for energy only. Avoid a mono downmix that
    # could make opposite-polarity stereo look like an interruption.
    buf=array.array("h")
    buf.frombytes(a.stdout[2*192000:-2*192000])
    win=960
    energy = [sum(x*x for x in buf[i:i+win])/win/(32768**2)
              for i in range(0,len(buf)-win+1,win)]
    n=len(energy)
    active = sum(x>=1e-6 for x in energy)
    out=dict(audio_decoded=True,steady_seconds=round(n/100,2),
             active_10ms_windows=active,steady_signal=active >= 10)
    if not out["steady_signal"]:
        return out
    gaps=[]
    left=None
    for j,value in enumerate(energy):
        if value<1e-7:
            if left is None:
                left=j
        elif left is not None:
            if j-left>=2 and max(energy[max(0,left-10):left],default=0)>=1e-6 and max(energy[j:j+10],default=0)>=1e-6:
                gaps.append(j-left)
            left=None
    out.update(steady_rms_dbfs=round(10*math.log10(sum(energy)/n),2),
               steady_peak_dbfs=round(20*math.log10(max(map(abs,buf))/32768),2),
               internal_quiet_spans_20ms=len(gaps),longest_internal_quiet_ms=max(gaps,default=0)*10)
    return out


def stop_capture(adb,capture):
    """Return primitives only. Quiet spans can be musical or capture gaps."""
    result=dict(audio_decoded=False,steady_signal=None,internal_quiet_spans_20ms=None)
    if capture is None:
        return result
    folder,path=capture
    try:
        adb("emu","screenrecord","stop",optional=True,timeout=10)
        time.sleep(1)
        result.update(_signal(path))
    except Exception:
        pass
    finally:
        folder.cleanup()
    return result
