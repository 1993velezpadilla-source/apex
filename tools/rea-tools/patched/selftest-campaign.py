import hashlib,json,pathlib,platform,subprocess,sys,tempfile
P=pathlib.Path; rea=P(sys.argv[1]); silver=P(sys.argv[2]); checks=[]
def check(n,v):checks.append({'name':n,'passed':bool(v)})
def run(*a):return subprocess.run([str(rea),'audio-campaign',*map(str,a)],capture_output=True,text=True,timeout=600)
def sha(p):
 p=P(p)
 if p.is_dir():
  h=hashlib.sha256()
  for f in sorted(p.rglob('*')):
   if f.is_file(): h.update(f.relative_to(p).as_posix().encode());h.update(b'\0');h.update(f.read_bytes())
  return h.hexdigest()
 return hashlib.sha256(p.read_bytes()).hexdigest()
def load(p):return json.loads(p.read_text())
with tempfile.TemporaryDirectory() as t:
 t=P(t); dest=t/'fixture';r=run('--fixture','--profile','all','--directory',dest,'--tail-seconds',0);assert r.returncode==0,r.stderr+r.stdout
 m=load(dest/'campaign-index.json');check('complete',m['complete']);check('synthetic label',m['source_kind']=='synthetic_fixture' and not m['windows_vst3_verified']);check('dual rate',[x['sample_rate'] for x in m['rates']]==[44100,48000]);check('18 captures',sum(x['captures'] for x in m['rates'])==18);check('host hash',m['host_report_sha256']==sha(dest/'host'/'host-check.json'))
 for x in m['rates']:
  rate=x['sample_rate'];dry=dest/f'dry-{rate}';wet=dest/f'capture-{rate}';c=load(wet/'campaign.json');check(str(rate)+' manifest hash',x['probe_manifest_sha256']==sha(dry/'manifest.json'));check(str(rate)+' campaign hash',x['campaign_sha256']==sha(wet/'campaign.json'));check(str(rate)+' selection',len(c['results'])==9 and c['complete'] and c['source_kind']=='synthetic_fixture')
  for row in c['results']:
   d=wet/row['id'];check(str(rate)+' '+row['id']+' hashes',sha(d/'wet.wav')==row['wet_sha256'] and sha(d/'capture.json')==row['capture_sha256'])
 check('overwrite rejected',run('--fixture','--directory',dest).returncode!=0)
 for profile,count in [('eq',3),('compressor',6)]:
  d=t/profile;r=run('--fixture','--profile',profile,'--directory',d,'--tail-seconds',0);assert r.returncode==0,r.stdout+r.stderr;v=load(d/'campaign-index.json');check(profile+' selection',v['complete'] and all(x['captures']==count for x in v['rates']))
 d=t/'blocked';before=sha(silver);r=run('--plugin',silver,'--directory',d,'--profile','eq','--tail-seconds',0);m=load(d/'campaign-index.json')
 if platform.system()=='Windows':
  check('Windows real gate',r.returncode==0 and m['complete'] and m['windows_vst3_verified']);check('real campaign evidence',[x['sample_rate'] for x in m['rates']]==[44100,48000] and sum(x['captures'] for x in m['rates'])==6);check('original unchanged',sha(silver)==before);check('host real evidence',sum(x['status']=='pass' for x in load(d/'host'/'host-check.json')['checks'])>=8)
 else:
  check('Windows real gate',r.returncode!=0 and not m['complete'] and not m['windows_vst3_verified']);check('no real campaign',not m['rates'] and not (d/'capture-44100').exists());check('original unchanged',sha(silver)==before);check('host blocker evidence',any(x['status']=='blocked' for x in load(d/'host'/'host-check.json')['checks']))
 check('invalid profile',run('--fixture','--profile','bad','--directory',t/'bad').returncode!=0);check('invalid fixture settings',run('--fixture','--settings','fake','--directory',t/'bad').returncode!=0)
report={'passed':sum(x['passed'] for x in checks),'total':len(checks),'checks':checks};(P(__file__).parent/'campaign-test-results.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report));sys.exit(report['passed']!=report['total'])
