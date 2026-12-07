import csv,io,json,subprocess,pathlib,sys,math
p=pathlib.Path('research/la2a-silver/evidence/stage182-apex-final/stage180-vs-silver.csv')
refs=[r for r in csv.DictReader(p.open()) if r['kind']=='gain-threshold']
assert len(refs)==15
rows=[]
for r in refs:
 text=subprocess.check_output([sys.argv[1],r['apexPeakReduction'],r['apexGainDb'],r['inputDbfs']],text=True)
 values={x['model']:[float(x[k]) for k in ('h1','h2','h3','thd15')] for x in csv.DictReader(io.StringIO(text))}
 target=[float(r[k]) for k in ('silverFundamentalGainDb','silverH2Dbc','silverH3Dbc','silverThdDb')]
 assert len(values)==4 and all(math.isfinite(v) for a in values.values() for v in a)
 # Establish that the current native harness reproduces the previous offline renderer.
 for model,prefix in [('stage157','stage157'),('stage180','stage176')]:
    old=[float(r[prefix+k]) for k in ('FundamentalGainDb','H2Dbc','H3Dbc')]
    assert all(abs(a-b)<.15 for a,b in zip(values[model],old)), (r['id'],model,values[model],old)
 errors={m:[abs(a-b) for a,b in zip(v[:3],target[:3])] for m,v in values.items()}
 row=dict(id=r['id'],silver=target,models=values,errors=errors)
 rows.append(row);print(json.dumps(row))
# Do not score THD unless identical harmonic accounting is independently verified.
gate=all(all(a<=b+.1 for a,b in zip(r['errors']['stage192'],r['errors']['stage189'])) for r in rows)
summary={m:[sum(r['errors'][m][i] for r in rows)/len(rows) for i in range(3)] for m in rows[0]['errors']}
out=dict(rows=rows,mean_absolute_H1_H2_H3_error=summary,residual_no_regression_gate=gate,scope='15 prior direct Silver captures; interpolated gain calibration; THD15 reported not gated')
pathlib.Path('stage193-metrics.json').write_text(json.dumps(out,indent=2))
print(json.dumps(dict(mean_absolute_H1_H2_H3_error=summary,residual_no_regression_gate=gate)))
