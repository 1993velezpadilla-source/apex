from pathlib import Path
import subprocess,sys
out=Path(sys.argv[1]);base=out.with_name('stage184-generated.h')
subprocess.run([sys.executable,str(Path(__file__).with_name('opto-stage184-generate.py')),str(base)],check=True)
s=base.read_text()
parts=['#pragma once\n#include "stage184-generated.h"\n']
for name,pre,post in [('NoPreBias',True,False),('NoPostBias',False,True),('NoBothBias',True,True)]:
    v=s.replace('Stage184OptoCandidate',name)
    for enabled,old,new in [(pre,'const double bias = biasBase + 0.35 * asym;','const double bias = 0.0; (void)biasBase; (void)asym;'),(post,'constexpr double bias = 0.08;','constexpr double bias = 0.0;')]:
        if enabled:
            assert v.count(old)==1,old
            v=v.replace(old,new)
    parts.append(v.replace('#pragma once',''))
out.write_text('\n'.join(parts))
