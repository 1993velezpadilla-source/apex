import sys, array,math
t=sys.argv[1]
def read(f):
    a=array.array('f')
    with open(f,'rb') as h:a.frombytes(h.read())
    return a
a,b=read(t+'-0.bin'),read(t+'-1.bin')
assert len(a)==len(b) and len(a)>0
n=0;peak=0.;err=0.
for x,y in zip(a,b):
    assert math.isfinite(x) and math.isfinite(y)
    if x!=y:
        n+=1;peak=max(peak,abs(x-y));err+=(x-y)**2
print(t, 'scalar values',len(a),'different',n,'peak delta',peak,'rms delta',math.sqrt(err/len(a)))
if n:sys.exit(1)
