import json
from itertools import product
import numpy as np
from scipy import signal
BLOCK=128

def design(fs,fc,hp):
    wn=fs/np.pi*np.arctan(np.tan(np.pi*fc/fs)*(1/.987 if hp else .987))
    s=signal.ellip(12,.01,100,wn,btype='highpass' if hp else 'lowpass',fs=fs,output='sos')
    s[0,:3]/=abs(signal.sosfreqz(s,worN=[fs/2 if hp else 0],fs=fs)[1][0])
    return s

def run_case(fs,fc,hp,history_ms):
    n=BLOCK*int(fs*2/BLOCK); t=np.arange(n)/fs
    x=.3*np.sin(2*np.pi*fc*t)+.2*np.sin(2*np.pi*fc*2.2*t+.9)+.1*np.sin(2*np.pi*37*t)+.025*np.random.default_rng(123).standard_normal(n)
    sos=[design(fs,f,hp) for f in [fc,fc*1.5,fc*.75,fc*2]]
    oracle=[signal.sosfilt(s,x) for s in sos]
    fade_n=int(np.ceil(.02*fs/BLOCK))*BLOCK
    weight=.5-.5*np.cos(np.pi*np.arange(fade_n)/(fade_n-1))
    history=int(fs*history_ms/1000); event_blocks=max(1,int(.007*fs/BLOCK)); first=int(.5*fs/BLOCK)
    active=0; state=np.zeros((6,2)); target=None; pending=None; pos=0
    requests=started=completed=superseded=max_replay=0
    max_blend_jump=max_error=sum_err=sum_ref=peak=0.; finite=True
    for block,start in enumerate(range(0,n,BLOCK)):
        if block>=first and (block-first)%event_blocks==0 and start<fs*1.5:
            requests+=1
            if pending is not None: superseded+=1
            pending=0 if requests%5==0 else 1+(requests-1)%3
        if target is None and pending is not None:
            candidate=pending; pending=None
            if candidate!=active:
                target=candidate; pos=0; started+=1
                replay=x[max(0,start-history):start]; max_replay=max(max_replay,len(replay))
                next_state=np.zeros((6,2))
                if len(replay): _,next_state=signal.sosfilt(sos[target],replay,zi=next_state)
        inp=x[start:start+BLOCK]
        a,state=signal.sosfilt(sos[active],inp,zi=state)
        ref=oracle[active][start:start+BLOCK]
        if target is not None:
            b,next_state=signal.sosfilt(sos[target],inp,zi=next_state)
            w=weight[pos:pos+BLOCK]; out=a+w*(b-a)
            ref=ref+w*(oracle[target][start:start+BLOCK]-ref)
            dw=np.diff(np.r_[weight[pos-1] if pos else 0.,w]); max_blend_jump=max(max_blend_jump,float(max(abs(dw*(b-a)))))
            pos+=BLOCK
            if pos==fade_n: active=target;state=next_state;target=None;completed+=1
        else: out=a
        err=out-ref; max_error=max(max_error,float(max(abs(err))));sum_err+=float(err@err);sum_ref+=float(ref@ref);peak=max(peak,float(max(abs(out))));finite &= bool(np.isfinite(out).all())
    return dict(fs=fs,fc=fc,hp=hp,history_ms=history_ms,requests=requests,started=started,completed=completed,superseded=superseded,peak=peak,finite=finite,max_error=max_error,relative_rms=float(np.sqrt(sum_err/max(sum_ref,1e-30))),max_blend_jump=max_blend_jump,max_replay=max_replay,peak_section_samples=(max_replay+2*BLOCK)*6,history_bytes=history*8)

if __name__=='__main__':
    print(json.dumps([run_case(*v) for v in product((48000,192000),(5,20,100,1000),(False,True),(20,100,500))],indent=2,allow_nan=False))
