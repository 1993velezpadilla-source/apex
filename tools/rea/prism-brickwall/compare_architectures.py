import json
import numpy as np
from scipy import signal

# Independent engineering targets; not measurements of the reference.
CANDIDATES = ('elliptic12', 'butter16', 'butter24', 'fir4095')

def run():
    results=[]
    for name in CANDIDATES:
        cases=[]
        for fs in (44100,48000,96000,192000):
          for fc in (100,1000,8000):
            for hp in (False,True):
              pass_edge=fc*(1.1 if hp else .9)
              stop_edge=fc*(.8 if hp else 1.2)
              pass_f=np.linspace(pass_edge,fs/2,8192) if hp else np.linspace(0,pass_edge,8192)
              stop_f=np.linspace(0,stop_edge,8192) if hp else np.linspace(stop_edge,fs/2,8192)
              btype='highpass' if hp else 'lowpass'
              if name=='fir4095':
                b=signal.firwin(4095,(pass_edge+stop_edge)/2,window=('kaiser',signal.kaiser_beta(100)),pass_zero=not hp,fs=fs)
                freq=np.linspace(0,fs/2,65537)
                _,h=signal.freqz(b,worN=131072,fs=fs,include_nyquist=True)
                # FFT grid for FIR; interpolate complex magnitude, not phase.
                grid=np.linspace(0,fs/2,len(h)); mag=abs(h)
                response=lambda f: np.interp(f,grid,mag)
                y=np.cumsum(b); dc=b.sum(); latency=2047/fs*1000
              else:
                if name=='elliptic12': sos=signal.ellip(12,.1,100,fc,btype=btype,fs=fs,output='sos')
                else: sos=signal.butter(int(name[6:]),fc,btype=btype,fs=fs,output='sos')
                anchor=fs/2 if hp else 0
                sos[0,:3]/=abs(signal.sosfreqz(sos,worN=[anchor],fs=fs)[1][0])
                response=lambda f: abs(signal.sosfreqz(sos,worN=f,fs=fs)[1])
                dc=float(np.real(signal.sosfreqz(sos,worN=[0],fs=fs)[1][0])); y=signal.sosfilt(sos,np.ones(max(16384,int(300*fs/fc)))); latency=0.
              pass_db=20*np.log10(np.maximum(response(pass_f),1e-30)); stop_db=20*np.log10(np.maximum(response(stop_f),1e-30))
              bad=np.flatnonzero(abs(y-dc)>.001); settle=(bad[-1]+1)/fs*1000 if bad.size else 0.
              assert np.all(np.isfinite(y)) and np.all(np.isfinite(pass_db)) and np.all(np.isfinite(stop_db))
              cases.append(dict(fs=fs,fc=fc,hp=hp,pass_abs_db=float(max(abs(pass_db))),stop_db=float(max(stop_db)),settle_ms=settle,latency_ms=latency))
        results.append(dict(candidate=name,cases=len(cases),worst_pass_abs_db=max(x['pass_abs_db'] for x in cases),worst_stop_db=max(x['stop_db'] for x in cases),worst_settle_ms=max(x['settle_ms'] for x in cases),max_algorithmic_delay_ms=max(x['latency_ms'] for x in cases),pass_count=sum(x['pass_abs_db']<=.11 and x['stop_db']<=-99 for x in cases),details=cases))
    return results
if __name__=='__main__':
    print(json.dumps(run(),indent=2))
