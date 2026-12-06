"""Measure paced APEX engine cases on Windows. No claim of app/device parity."""
import csv, ctypes, hashlib, json, pathlib, queue, re, subprocess, sys, threading, time
from ctypes import wintypes
import psutil

kernel=ctypes.WinDLL("kernel32",use_last_error=True)
kernel.OpenProcess.argtypes=[wintypes.DWORD,wintypes.BOOL,wintypes.DWORD]
kernel.OpenProcess.restype=wintypes.HANDLE
kernel.QueryProcessCycleTime.argtypes=[wintypes.HANDLE,ctypes.POINTER(ctypes.c_ulonglong)]
kernel.QueryProcessCycleTime.restype=wintypes.BOOL
kernel.CloseHandle.argtypes=[wintypes.HANDLE]
kernel.CloseHandle.restype=wintypes.BOOL
def cycles(pid):
    h=kernel.OpenProcess(0x1000,False,pid)
    if not h: raise ctypes.WinError(ctypes.get_last_error())
    try:
        v=ctypes.c_ulonglong()
        if not kernel.QueryProcessCycleTime(h,ctypes.byref(v)): raise ctypes.WinError(ctypes.get_last_error())
        return v.value
    finally: kernel.CloseHandle(h)
def snapshot(proc):
    t=proc.cpu_times()
    return (time.monotonic(),t.user+t.system,proc.memory_info().rss,cycles(proc.pid))

def main():
    exe,wav,out=map(lambda p:pathlib.Path(p).resolve(),sys.argv[1:4])
    out.mkdir(parents=True,exist_ok=True)
    print("WAV SHA256",hashlib.sha256(wav.read_bytes()).hexdigest(),flush=True)
    p=subprocess.Popen([str(exe),"--dummy-playback-wav="+str(wav)],stdout=subprocess.PIPE,stderr=subprocess.STDOUT,text=True,encoding="utf-8",errors="replace",bufsize=1)
    proc=psutil.Process(p.pid)
    events=queue.Queue()
    def read():
        for line in p.stdout:
            event=line.strip()
            snap=None
            if event.startswith(("[APEX-DUMMY-BEGIN]","[APEX-DUMMY-END]")):
                try: snap=snapshot(proc)
                except Exception as e: events.put(("ERROR "+str(e),None)); return
            events.put((event,snap))
        events.put((None,None))
    threading.Thread(target=read,daemon=True).start()
    active=None
    rows=[]
    evidence={}
    deadline=time.monotonic()+180
    try:
        with (out/"apex-dummy.log").open("w",encoding="utf-8") as log:
            while time.monotonic()<deadline:
                try: line,snap=events.get(timeout=.05)
                except queue.Empty:
                    if active is not None and p.poll() is None:
                        peak=max(peak,proc.memory_info().rss)
                    continue
                if line is None: break
                print(line,flush=True); log.write(line+"\n"); log.flush()
                if line.startswith("ERROR "): raise RuntimeError(line)
                if line.startswith("[APEX-DUMMY-BEGIN]"):
                    if active is not None or snap is None: raise RuntimeError("Invalid begin marker")
                    active=int(line.split("=")[-1]); base=snap; peak=snap[2]
                elif line.startswith("[APEX-DUMMY-END]"):
                    if active!=int(line.split("=")[-1]) or snap is None: raise RuntimeError("Invalid end marker")
                    span=snap[0]-base[0]
                    if span<5 or snap[3]<=base[3]: raise RuntimeError("Invalid measurement window")
                    evidence[active]=dict(cpu_sample_seconds=span,cpu_one_core_pct=100*(snap[1]-base[1])/span,peak_rss_bytes=max(peak,snap[2]),process_cycles=snap[3]-base[3])
                    active=None
                elif line.startswith("[APEX-DUMMY] "):
                    fields=dict(re.findall(r"(\w+)=([^\s]+)",line))
                    n=int(fields["tracks"])
                    row=dict(tracks=n,fx=0,wall_seconds=float(fields["wall_seconds"]),transport_seconds=float(fields["transport_seconds"]),master_peak=float(fields["peak"]),callbacks=int(fields["callbacks"]),frames=int(fields["frames"]),p50_us=float(fields["p50_us"]),p95_us=float(fields["p95_us"]),p99_us=float(fields["p99_us"]),engine_overruns=int(fields["engine_overruns"]),late_starts=int(fields["late_starts"]),nonfinite=int(fields["nonfinite"]),**evidence[n])
                    rows.append(row)
                    with (out/"matrix-verified.csv").open("w",newline="") as f:
                        w=csv.DictWriter(f,fieldnames=list(row));w.writeheader();w.writerows(rows)
                    print(json.dumps(row),flush=True)
            else: raise RuntimeError("APEX deadline exceeded")
        if p.wait(timeout=10)!=0 or active is not None or [r["tracks"] for r in rows]!=[1,8,16,32,64,128]: raise RuntimeError("Incomplete APEX matrix")
    finally:
        if p.poll() is None: p.kill();p.wait()
if __name__=="__main__": main()
