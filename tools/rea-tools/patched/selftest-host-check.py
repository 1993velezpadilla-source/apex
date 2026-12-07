import hashlib,json,pathlib,platform,subprocess,sys,tempfile
P=pathlib.Path; rea=P(sys.argv[1]); silver=P(sys.argv[2]); results=[]
def check(n,v): results.append({'test':n,'passed':bool(v)})
def run(*a):return subprocess.run([str(rea),'audio-host-check',*map(str,a)],capture_output=True,text=True,timeout=180)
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
 t=P(t)
 for ch in (1,2):
  dest=t/f'check{ch}'; r=run('--directory',dest,'--channels',ch); m=load(dest/'host-check.json')
  check(f'{ch}ch return',r.returncode==0);check(f'{ch}ch readiness',m['complete'] and m['synthetic_ready']);check(f'{ch}ch no real claim',not m['windows_vst3_verified'] and not m['real_vst3_render_verified']);check(f'{ch}ch rates',{c['sample_rate'] for c in m['captures']}=={44100,48000});check(f'{ch}ch channel consistency',all(c['channels']==ch for c in m['captures']))
  for c in m['captures']:
   i=c['id'];check(i+' hashes',c['capture_sha256']==sha(dest/i/'capture.json') and c['wet_sha256']==sha(dest/i/'wet.wav') and c['dry_sha256']==sha(dest/(i+'.wav')))
  check(f'{ch}ch reject overwrite',run('--directory',dest).returncode!=0)
 dest=t/'blocked'; before=sha(silver);r=run('--directory',dest,'--require-windows','--plugin',silver);m=load(dest/'host-check.json')
 if platform.system()=='Windows':
  check('Windows real gate return',r.returncode==0);check('Windows gate synthetic readiness',m['synthetic_ready']);check('Windows gate real capture',m['windows_vst3_verified'] and m['real_vst3_render_verified'] and len(m['captures'])==4);check('Windows gate recorded',sum(c['check'].startswith('vst3-') and c['status']=='pass' for c in m['checks'])==2);check('original untouched',sha(silver)==before)
 else:
  check('Windows gate return',r.returncode!=0);check('Windows gate synthetic readiness',m['synthetic_ready']);check('Windows gate no real capture',not m['real_vst3_render_verified'] and len(m['captures'])==2);check('Windows gate recorded',any(c['check']=='real_vst3' and c['status']=='blocked' for c in m['checks']));check('original untouched',sha(silver)==before)
 check('reject invalid channel',run('--directory',t/'bad','--channels',3).returncode!=0);check('reject invalid timeout',run('--directory',t/'bad','--timeout',0).returncode!=0);check('reject plugin name without plugin',run('--directory',t/'bad','--plugin-name','foo').returncode!=0)
 report={'passed':sum(r['passed'] for r in results),'total':len(results),'results':results};(P(__file__).parent/'host-check-test-results.json').write_text(json.dumps(report,indent=2)+'\n');print(json.dumps(report));sys.exit(report['passed']!=report['total'])
