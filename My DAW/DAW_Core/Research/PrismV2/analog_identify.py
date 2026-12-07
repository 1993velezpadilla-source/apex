import hashlib,io,sys,zipfile,json
import numpy as np
from scipy.io import wavfile
expected={'bell-':'f73e90c4ea036b42e71cc0501a4b80b3b69eef918fc900dc9a61435b1de43588','heldout-':'c4bb407b8b573afbfac75a1b0fe01310e67cb618916cbc7c2a3eaa63cade3502'}
path,prefix,out=sys.argv[1:]
assert hashlib.sha256(open(path,'rb').read()).hexdigest()==expected[prefix]
def analog(c):
    x=np.array([sum(c),2*(c[0]-c[2]),c[0]-c[1]+c[2]])
    return (x/x[0]).tolist()
rows=[]
with zipfile.ZipFile(path) as z:
    for n in sorted(z.namelist()):
        if not(n.startswith(prefix) and n.endswith('.wav')):continue
        sr,y=wavfile.read(io.BytesIO(z.read(n)))
        h=y[sr//4:sr//4+8192,0].astype(float)*4
        a=np.r_[1,np.linalg.lstsq(np.column_stack([h[2:-1],h[1:-2]]),-h[3:],rcond=None)[0]]
        b=np.convolve(h,a)[:3]
        assert max(abs(np.roots(a)))<1
        rows.append(dict(file=n,sr=sr,a=a.tolist(),b=b.tolist(),analog_a=analog(a),analog_b=analog(b)))
assert len(rows)==(18 if prefix=='bell-' else 32)
with open(out,'w') as f:json.dump(rows,f,indent=2)
print('Identified',len(rows),'curves; not a predictive model')
