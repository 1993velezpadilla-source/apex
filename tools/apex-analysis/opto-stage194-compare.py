import csv,io,json,subprocess,pathlib,sys,math
p=pathlib.Path('research/la2a-silver/evidence/stage182-apex-final/stage180-vs-silver.csv')
refs=[r for r in csv.DictReader(p.open()) if float(r['frequencyHz'])==1000]
assert len(refs)==20
rows=[]
for r in refs:
    text=subprocess.check_output([sys.argv[1],r['apexPeakReduction'],r['apexGainDb'],r['inputDbfs']],text=True)
    values={x['model']:[float(x[k]) for k in ('h1','h2','h3','thd15')] for x in csv.DictReader(io.StringIO(text))}
    target=[float(r[k]) for k in ('silverFundamentalGainDb','silverH2Dbc','silverH3Dbc')]
    assert set(values)=={'stage157','stage184','stage189','stage194'}
    assert all(math.isfinite(v) for a in values.values() for v in a)
    old=[float(r['stage157'+k]) for k in ('FundamentalGainDb','H2Dbc','H3Dbc')]
    assert all(abs(a-b)<.15 for a,b in zip(values['stage157'],old)),r['id']
    gain=float(r['apexGainDb'])
    expected='stage184' if gain>=16 else 'stage189'
    parity=max(abs(a-b) for a,b in zip(values['stage194'],values[expected]))
    errors={m:[abs(a-b) for a,b in zip(v[:3],target)] for m,v in values.items()}
    row=dict(id=r['id'],gain=gain,expected=expected,parity=parity,silver=target,models=values,errors=errors)
    rows.append(row);print(json.dumps(row))
high=[r for r in rows if r['gain']>=16]
assert len(high)==15
summary={m:[sum(r['errors'][m][i] for r in high)/len(high) for i in range(3)] for m in rows[0]['errors']}
gate=all(r['parity']<.001 for r in rows)
out=dict(rows=rows,high_gain_mean_absolute_H1_H2_H3_error=summary,guard_parity_gate=gate,scope='known-reference validity guard, not independent Silver calibration; no 8x residual')
pathlib.Path('stage194-metrics.json').write_text(json.dumps(out,indent=2))
print(json.dumps(dict(high_gain_mean_absolute_H1_H2_H3_error=summary,guard_parity_gate=gate)))
assert gate
