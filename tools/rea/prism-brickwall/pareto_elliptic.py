import json, numpy as np
from scipy import signal
from itertools import product

def case(n,rp,shift,fs,fc,hp,points):
    wp=fc*(1.1 if hp else .9); ws=fc*(.8 if hp else 1.2)
    wn=fs/np.pi*np.arctan(np.tan(np.pi*fc/fs)*(1/shift if hp else shift))
    sos=signal.ellip(n,rp,100,wn,btype='highpass' if hp else 'lowpass',fs=fs,output='sos')
    sos[0,:3]/=abs(signal.sosfreqz(sos,worN=[fs/2 if hp else 0],fs=fs)[1][0])
    pf=np.linspace(wp,fs/2,points) if hp else np.linspace(0,wp,points)
    sf=np.linspace(0,ws,points) if hp else np.linspace(ws,fs/2,points)
    def db(f):return 20*np.log10(np.maximum(abs(signal.sosfreqz(sos,worN=f,fs=fs)[1]),1e-30))
    pd=float(max(abs(db(pf)))); sd=float(max(db(sf)))
    if pd>.11 or sd>-99: return None
    t=np.tan(np.pi*wp/fs); ratios=np.geomspace(.01,1,points)
    f=fs/np.pi*np.arctan(t*(1/ratios if hp else ratios));f.sort()
    _,h=signal.sosfreqz(sos,worN=f,fs=fs)
    gd=float(max(-np.gradient(np.unwrap(np.angle(h)),f)/(2*np.pi))*1000)
    dc=signal.sosfreqz(sos,worN=[0],fs=fs)[1][0].real
    y=signal.sosfilt(sos,np.ones(max(16384,int(300*fs/fc))))
    bad=np.flatnonzero(abs(y-dc)>.001); settle=float((bad[-1]+1)/fs*1000 if bad.size else 0)
    if not np.isfinite(y).all() or settle>=len(y)/fs*1000:return None
    return dict(fs=fs,fc=fc,hp=hp,pass_db=pd,stop_db=sd,delay_ms=gd,settle_ms=settle)

def evaluate(n,rp,shift,configs,points):
    cases=[]
    for fs,fc,hp in configs:
        c=case(n,rp,shift,fs,fc,hp,points)
        if c is None:return None
        cases.append(c)
    return dict(order=n,ripple=rp,shift=shift,settle_ms=max(c['settle_ms'] for c in cases),delay_ms=max(c['delay_ms'] for c in cases),pass_db=max(c['pass_db'] for c in cases),stop_db=max(c['stop_db'] for c in cases),cases=len(cases))

def pareto(rows):
    return [a for a in rows if not any(b['settle_ms']<=a['settle_ms'] and b['delay_ms']<=a['delay_ms'] and (b['settle_ms']<a['settle_ms'] or b['delay_ms']<a['delay_ms']) for b in rows)]

def run():
    grid=list(product(range(8,15),(.01,.025,.05,.075,.1),[round(x,3) for x in np.arange(.925,1.051,.0125)]))
    rows=[]
    for n,rp,s in grid:
        r=evaluate(n,rp,s,[(48000,100,False),(48000,100,True)],1024)
        if r:rows.append(r)
    # Validate every coarse Pareto candidate plus baseline. Screening is not exhaustive over all digital configurations.
    finalists=pareto(rows)
    configs=list(product((44100,48000,96000,192000),(100,1000,8000),(False,True)))
    verified=[]
    for x in finalists:
        r=evaluate(x['order'],x['ripple'],x['shift'],configs,8192)
        if r: verified.append(r)
    base=evaluate(12,.1,1.,configs,8192)
    return dict(screened=len(grid),screen_passed=len(rows),screen_finalists=len(finalists),verified=verified,pareto=pareto(verified),baseline=base)
if __name__=='__main__':print(json.dumps(run(),indent=2))
