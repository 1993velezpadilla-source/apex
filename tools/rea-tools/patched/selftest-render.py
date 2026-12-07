import pathlib,tempfile,subprocess,sys,json,hashlib,platform,numpy as np,soundfile as sf
rea=sys.argv[1];root=pathlib.Path(__file__).resolve().parent; results=[]
def check(n,v): results.append({'test':n,'passed':bool(v)})
def run(*a): return subprocess.run([rea,*map(str,a)],capture_output=True,text=True,timeout=30)
def sha(p): return hashlib.sha256(p.read_bytes()).hexdigest()
with tempfile.TemporaryDirectory() as tmp:
 p=pathlib.Path(tmp)
 for rate,ch in [(44100,1),(48000,2)]:
  n=rate; t=np.arange(n)/rate; x=(.3*np.sin(2*np.pi*1000*t)).astype('float32'); data=np.stack([x*(1-.5*i) for i in range(ch)],axis=1); dry=p/f'{rate}.wav'; sf.write(dry,data,rate,subtype='FLOAT')
  out=p/str(rate); args=['audio-render','--fixture-gain-db',-6,'--input',dry,'--directory',out,'--tail-seconds',.1,'--block-size',128];r=run(*args);check(f'{rate} render',r.returncode==0);assert r.returncode==0,r.stderr
  m=json.loads((out/'capture.json').read_text()); y,sr=sf.read(out/'wet.wav',dtype='float32',always_2d=True)
  check(f'{rate} provenance',m['source_kind']=='synthetic_fixture' and m['plugin_files']==[] and m['input_sha256']==sha(dry) and m['output_sha256']==sha(out/'wet.wav'))
  check(f'{rate} sample shape',sr==rate and y.shape==(n+round(rate*.1),ch) and m['block_size']==128)
  check(f'{rate} gain',np.max(np.abs(y[:n]-data*10**(-6/20)))<1e-6)
  check(f'{rate} silence tail',np.max(np.abs(y[n:]))==0)
  r=run('audio-measure','--input',dry,'--output',out/'wet.wav','--tone-hz',1000,'--frames',n);check(f'{rate} REA measurement',r.returncode==0 and all(abs(c['gain_db']+6)<.001 for c in json.loads(r.stdout)['metrics']))
  check(f'{rate} reject overwrite',run(*args).returncode!=0)
 fake=p/'test.vst3';fake.write_bytes(b'MZ\x00\x00');out=p/'bad';r=run('audio-render','--plugin',fake,'--input',dry,'--directory',out)
 if platform.system()=='Windows': check('reject invalid Windows module',r.returncode!=0 and not out.exists())
 else: check('reject Windows module on Linux',r.returncode!=0 and 'Windows VST3 requires a Windows host' in r.stderr and not out.exists())
 check('reject invalid tail',run('audio-render','--fixture-gain-db',0,'--input',dry,'--directory',out,'--tail-seconds',-1).returncode!=0)
 check('reject invalid block',run('audio-render','--fixture-gain-db',0,'--input',dry,'--directory',out,'--block-size',0).returncode!=0)
 check('reject nonfinite gain',run('audio-render','--fixture-gain-db','nan','--input',dry,'--directory',out).returncode!=0)
 s=p/'settings.json';s.write_text('{}');check('reject fixture settings',run('audio-render','--fixture-gain-db',0,'--input',dry,'--directory',out,'--settings',s).returncode!=0)
 check('reject missing plugin',run('audio-render','--plugin',p/'missing.vst3','--input',dry,'--directory',out).returncode!=0)
 report={'passed':sum(x['passed'] for x in results),'total':len(results),'results':results};(root/'render-test-results.json').write_text(json.dumps(report,indent=2));print(report['passed'],report['total']);sys.exit(report['passed']!=report['total'])
