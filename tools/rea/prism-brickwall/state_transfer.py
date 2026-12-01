import json
from itertools import product
import numpy as np
from scipy import signal
from numba import njit

BLOCK=128

def design(fs,fc,hp):
    wn=fs/np.pi*np.arctan(np.tan(np.pi*fc/fs)*(1/.987 if hp else .987))
    s=signal.ellip(12,.01,100,wn,btype='highpass' if hp else 'lowpass',fs=fs,output='sos')
    s[0,:3]/=abs(signal.sosfreqz(s,worN=[fs/2 if hp else 0],fs=fs)[1][0])
    return s

@njit
def sample(x,s,z,h):
    for j in range(6):
        b0,b1,b2,a0,a1,a2=s[j]
        y=b0*x+z[j,0]
        z[j,0]=b1*x-a1*y+z[j,1]
        z[j,1]=b2*x-a2*y
        h[j,1]=h[j,0]; h[j,0]=x
        h[j,3]=h[j,2]; h[j,2]=y
        x=y
    return x

@njit
def transfer(method,s,z,h):
    # method 0 reset, 1 copy DF2T states, 2 retain last two section I/O
    # histories and recompute DF2T delays under new coefficients.
    nz=np.zeros_like(z); nh=np.zeros_like(h)
    if method==1:
        nz[:]=z; nh[:]=h
    elif method==2:
        nh[:]=h
        for j in range(6):
            b0,b1,b2,a0,a1,a2=s[j]
            x1,x2,y1,y2=h[j]
            nz[j,1]=b2*x1-a2*y1
            nz[j,0]=b1*x1-a1*y1+b2*x2-a2*y2
    return nz,nh

@njit
def simulate(x,sos,oracle,fs,method):
    fade_n=int(np.ceil(.02*fs/BLOCK))*BLOCK
    weight=.5-.5*np.cos(np.pi*np.arange(fade_n)/(fade_n-1))
    event_blocks=max(1,int(.007*fs/BLOCK)); first=int(.5*fs/BLOCK)
    active=0; state=np.zeros((6,2)); hist=np.zeros((6,4))
    target=-1; pending=-1; pos=0
    next_state=np.zeros_like(state); next_hist=np.zeros_like(hist)
    requests=started=completed=superseded=0
    max_error=sum_err=sum_ref=peak=max_jump=0.; finite=True
    for block,start in enumerate(range(0,len(x),BLOCK)):
        if block>=first and (block-first)%event_blocks==0 and start<fs*1.5:
            requests+=1
            if pending!=-1: superseded+=1
            pending=0 if requests%5==0 else 1+(requests-1)%3
        if target==-1 and pending!=-1:
            candidate=pending; pending=-1
            if candidate!=active:
                target=candidate; pos=0; started+=1
                next_state,next_hist=transfer(method,sos[target],state,hist)
        for i in range(start,start+BLOCK):
            a=sample(x[i],sos[active],state,hist)
            ref=oracle[active,i]
            if target!=-1:
                b=sample(x[i],sos[target],next_state,next_hist)
                w=weight[pos]; prev=weight[pos-1] if pos else 0.
                out=a+w*(b-a)
                ref=ref+w*(oracle[target,i]-ref)
                max_jump=max(max_jump,abs((w-prev)*(b-a)))
                pos+=1
                if pos==fade_n:
                    active=target; state=next_state; hist=next_hist; target=-1; completed+=1
            else: out=a
            err=out-ref;max_error=max(max_error,abs(err));sum_err+=err*err;sum_ref+=ref*ref;peak=max(peak,abs(out));finite=finite and np.isfinite(out)
    return requests,started,completed,superseded,peak,finite,max_error,np.sqrt(sum_err/max(sum_ref,1e-30)),max_jump

def run():
    rows=[]
    for fs,fc,hp in product((48000,192000),(5,20,100,1000),(False,True)):
        n=BLOCK*int(fs*2/BLOCK);t=np.arange(n)/fs
        x=.3*np.sin(2*np.pi*fc*t)+.2*np.sin(2*np.pi*fc*2.2*t+.9)+.1*np.sin(2*np.pi*37*t)+.025*np.random.default_rng(123).standard_normal(n)
        sos=np.array([design(fs,f,hp) for f in [fc,fc*1.5,fc*.75,fc*2]])
        oracle=np.array([signal.sosfilt(s,x) for s in sos])
        for method in range(3):
            r=simulate(x,sos,oracle,fs,method)
            rows.append(dict(fs=fs,fc=fc,hp=hp,method=('reset','copy','section_history')[method],**dict(zip(('requests','started','completed','superseded','peak','finite','max_error','relative_rms','max_blend_jump'),r))))
    return rows

if __name__=='__main__':print(json.dumps(run(),indent=2,allow_nan=False))
