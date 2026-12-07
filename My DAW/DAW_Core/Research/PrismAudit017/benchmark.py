import json, sys, time, statistics
from pathlib import Path
import numpy as np
import pedalboard as pb

root=Path(sys.argv[1])
binary=next(p for p in root.rglob("*.vst3") if p.is_file())
sr=48000
signal=np.random.default_rng(1605).normal(0,.03,(2,262144)).astype(np.float32)
rows=[]
for phase in (0,1):
    for count in (1,8,16,24):
        for block in (64,128,512):
            fx=pb.load_plugin(str(binary),initialization_timeout=30)
            phase_key=next(k for k in fx.parameters if k in ("phase_mode","phase","processing_mode"))
            fx.parameters[phase_key].raw_value=float(phase)
            for i in range(1,25):
                prefix=f"band_{i:02d}_"
                fx.parameters[prefix+"enabled"].raw_value=float(i<=count)
                fx.parameters[prefix+"bypass"].raw_value=0.
                if i<=count:
                    setattr(fx,prefix+"frequency_hz",100*100**((i-1)/max(1,count-1)))
                    setattr(fx,prefix+"gain_db",3 if i%2 else -3)
                    setattr(fx,prefix+"q_q","Q 1.00")
                    assert str(getattr(fx,prefix+"q_q")) == "Q 1.00"
            readback={k:str(getattr(fx,k)) for k in fx.parameters}
            for _ in range(2):
                fx(signal,sr,buffer_size=block,reset=False)
            times=[]
            for _ in range(5):
                t=time.perf_counter_ns()
                y=fx(signal,sr,buffer_size=block,reset=False)
                times.append((time.perf_counter_ns()-t)/1000/(signal.shape[1]/block))
                assert np.isfinite(y).all() and y.shape==signal.shape
            row=dict(phase=phase,bands=count,buffer=block,median_us=statistics.median(times),trials_us=times,parameters=readback)
            rows.append(row)
            print(json.dumps({k:v for k,v in row.items() if k!="parameters"}),flush=True)
            Path(sys.argv[2]).write_text(json.dumps(rows,indent=2))
assert len(rows)==24
