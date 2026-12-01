import numpy as np
from scipy import signal
import json

def run(baseline=False):
    rows=[]
    for ripple in ((.1,) if baseline else (.01,.025,.05,.075,.1)):
      for reject in ((100.,) if baseline else (99.5,100.,105.)):
        cases=[]
        for fs in (44100,48000,96000,192000):
          for fc in (100,1000,8000):
            for hp in (False,True):
              wp=fc*(1.1 if hp else .9); ws=fc*(.8 if hp else 1.2)
              order,wn=(12,fc) if baseline else signal.ellipord(wp,ws,ripple,reject,fs=fs)
              sos=signal.ellip(order,ripple,reject,wn,btype='highpass' if hp else 'lowpass',fs=fs,output='sos')
              anchor=fs/2 if hp else 0
              sos[0,:3]/=abs(signal.sosfreqz(sos,worN=[anchor],fs=fs)[1][0])
              pf=np.linspace(wp,fs/2,8192) if hp else np.linspace(0,wp,8192)
              sf=np.linspace(0,ws,8192) if hp else np.linspace(ws,fs/2,8192)
              db=lambda f:20*np.log10(np.maximum(abs(signal.sosfreqz(sos,worN=f,fs=fs)[1]),1e-30))
              passdb=float(max(abs(db(pf)))); stopdb=float(max(db(sf)))
              dc=signal.sosfreqz(sos,worN=[0],fs=fs)[1][0].real
              y=signal.sosfilt(sos,np.ones(max(16384,int(300*fs/fc))))
              bad=np.flatnonzero(abs(y-dc)>.001); settle=float((bad[-1]+1)/fs*1000 if bad.size else 0)
              # Passband phase derivative near the edge; same dense warped grid for all designs.
              t=np.tan(np.pi*wp/fs); ratios=np.geomspace(.01,1,4096)
              f=fs/np.pi*np.arctan(t*(1/ratios if hp else ratios)); f.sort()
              _,h=signal.sosfreqz(sos,worN=f,fs=fs)
              gd=float(max(-np.gradient(np.unwrap(np.angle(h)),f)/(2*np.pi))*1000)
              cases.append(dict(fs=fs,fc=fc,hp=hp,order=int(order),pass_db=passdb,stop_db=stopdb,settle_ms=settle,delay_ms=gd,dc=float(dc),passed=bool(np.isfinite(y).all() and settle<len(y)/fs*1000 and passdb<=.11 and stopdb<=-99)))
        rows.append(dict(ripple=ripple,reject=reject,cases=len(cases),passed=sum(x['passed'] for x in cases),max_order=max(x['order'] for x in cases),min_order=min(x['order'] for x in cases),pass_db=max(x['pass_db'] for x in cases),stop_db=max(x['stop_db'] for x in cases),settle_ms=max(x['settle_ms'] for x in cases),delay_ms=max(x['delay_ms'] for x in cases),details=cases))
    return rows
if __name__=='__main__':
    import sys
    print(json.dumps(run('--baseline' in sys.argv),indent=2))
