#!/usr/bin/env python3
"""REA offline campaign runner. No licensing bypass; real renders require compatible authorized host."""
import argparse, hashlib, json, pathlib, re, subprocess, sys, math
P=pathlib.Path

def sha(p):
    h=hashlib.sha256()
    with p.open('rb') as f:
        for block in iter(lambda:f.read(1048576),b''): h.update(block)
    return h.hexdigest()

def load(p): return json.loads(p.read_text(encoding='utf-8'))
def save(p,o):
    with p.open('x',encoding='utf-8') as f: json.dump(o,f,indent=2,allow_nan=False);f.write('\n')
def child(root,name):
    if not isinstance(name,str) or not re.fullmatch(r'[A-Za-z0-9_.-]+',name) or name in ('.','..'): raise ValueError('Unsafe filename')
    p=root/name
    if p.is_symlink(): raise ValueError('Symlink not allowed in campaign data')
    return p

def manifest(root):
    path=child(root,'manifest.json'); m=load(path)
    if m.get('schema')!='rea.audio-probes.v0.4' or m.get('sample_rate') not in (44100,48000) or m.get('channels') not in (1,2): raise ValueError('Unsupported probe manifest')
    ids=set()
    if not isinstance(m.get('entries'),list) or not 1<=len(m['entries'])<=50: raise ValueError('Invalid probe count')
    for e in m['entries']:
        id=e['id']; child(root,id)
        if id in ids or e['kind'] not in ('audio-measure','audio-dynamics','audio-response') or not isinstance(e['frames'],int) or not 0<e['frames']<=m['sample_rate']*180: raise ValueError('Invalid/duplicate probe')
        ids.add(id)
        if sha(child(root,e['dry']))!=e['dry_sha256']: raise ValueError('Dry hash mismatch: '+id)
        if e['kind']!='audio-measure' and not e['plan']: raise ValueError('Plan required')
        if e['plan'] and sha(child(root,e['plan']))!=e['plan_sha256']: raise ValueError('Plan hash mismatch: '+id)
    return m,sha(path)

def run(cmd,timeout):
    try: r=subprocess.run(list(map(str,cmd)),capture_output=True,text=True,timeout=timeout)
    except subprocess.TimeoutExpired: raise ValueError('Child timeout')
    if r.returncode: raise ValueError('Child failed: '+r.stderr[-3000:])
    start=r.stdout.find('{')
    if start<0: raise ValueError('Child produced no JSON report')
    return json.JSONDecoder().raw_decode(r.stdout[start:])[0]

def check_capture(root,e,m,kind,settings,block):
    folder=child(root,e['id']); cap=load(child(folder,'capture.json')); wet=child(folder,'wet.wav')
    if cap.get('schema')!='rea.audio-render.v0.5' or cap.get('source_kind')!=kind or cap.get('input_sha256')!=e['dry_sha256'] or cap.get('output_sha256')!=sha(wet) or cap.get('sample_rate')!=m['sample_rate'] or cap.get('channels')!=m['channels'] or cap.get('input_frames')!=e['frames'] or cap.get('block_size')!=block or cap.get('requested_settings')!=settings: raise ValueError('Capture provenance mismatch: '+e['id'])
    if kind=='vst3' and not cap.get('plugin_files'): raise ValueError('Missing plugin identity')
    return cap,wet

def main():
    p=argparse.ArgumentParser(description=__doc__); sub=p.add_subparsers(dest='action',required=True)
    c=sub.add_parser('capture'); c.add_argument('--probes',type=P,required=True);c.add_argument('--directory',type=P,required=True);g=c.add_mutually_exclusive_group(required=True);g.add_argument('--plugin',type=P);g.add_argument('--fixture-gain-db',type=float);c.add_argument('--settings',type=P);c.add_argument('--plugin-name');c.add_argument('--block-size',type=int,default=512);c.add_argument('--tail-seconds',type=float,default=1);c.add_argument('--timeout',type=int,default=120);c.add_argument('--only',nargs='+')
    a=sub.add_parser('analyze');a.add_argument('--probes',type=P,required=True);a.add_argument('--captures',type=P,required=True);a.add_argument('--directory',type=P,required=True);a.add_argument('--rea',type=P,required=True);a.add_argument('--latency',type=int,required=True,help='Explicit independently verified alignment, not automatic host latency');a.add_argument('--timeout',type=int,default=120)
    x=p.parse_args(); m,mhash=manifest(x.probes)
    if not 1<=x.timeout<=600: raise ValueError('Timeout outside 1–600 seconds')
    if x.directory.exists(): raise ValueError('Output directory exists')
    if x.action=='capture':
        if x.only and (len(set(x.only))!=len(x.only) or not set(x.only)<=set(e['id'] for e in m['entries'])): raise ValueError('Unknown/duplicate selection')
        if x.fixture_gain_db is not None and (not math.isfinite(x.fixture_gain_db) or x.settings or x.plugin_name): raise ValueError('Invalid fixture options')
        if not 16<=x.block_size<=8192 or not math.isfinite(x.tail_seconds) or not 0<=x.tail_seconds<=60: raise ValueError('Invalid block/tail')
        settings=load(x.settings) if x.settings else {};kind='vst3' if x.plugin else 'synthetic_fixture'; entries=[e for e in m['entries'] if not x.only or e['id'] in x.only]
        x.directory.mkdir(); results=[]; identity=None
        for e in entries:
            try:
                cmd=[sys.executable,P(__file__).with_name('audio-render.py'),'--input',child(x.probes,e['dry']),'--directory',child(x.directory,e['id']),'--block-size',x.block_size,'--tail-seconds',x.tail_seconds]
                cmd+=['--plugin',x.plugin] if x.plugin else ['--fixture-gain-db',x.fixture_gain_db]
                if x.settings: cmd+=['--settings',x.settings]
                if x.plugin_name: cmd+=['--plugin-name',x.plugin_name]
                run(cmd,x.timeout); cap,wet=check_capture(x.directory,e,m,kind,settings,x.block_size)
                ident=(cap['plugin'],cap['plugin_files'],cap['loaded_parameter_snapshot'],cap['applied_parameter_snapshot'])
                if identity is None: identity=ident
                if ident!=identity: raise ValueError('Plugin identity/parameters changed between fresh instances')
                results.append({'id':e['id'],'status':'captured','capture_sha256':sha(child(child(x.directory,e['id']),'capture.json')),'wet_sha256':sha(wet)})
            except Exception as err:
                results.append({'id':e['id'],'status':'failed','error':str(err)});break
        ok=len(results)==len(entries) and all(r['status']=='captured' for r in results)
        report={'schema':'rea.audio-suite.capture.v0.6','probe_manifest_sha256':mhash,'source_kind':kind,'settings':settings,'block_size':x.block_size,'tail_seconds':x.tail_seconds,'selected':[e['id'] for e in entries],'complete':ok,'results':results,'notes':'Fresh instance per probe. Loaded defaults are not a verified factory preset.'}
        save(x.directory/'campaign.json',report);print(json.dumps(report));return 0 if ok else 1
    if x.latency<0: raise ValueError('Latency must be nonnegative')
    report=load(child(x.captures,'campaign.json'))
    if report.get('schema')!='rea.audio-suite.capture.v0.6' or report.get('complete') is not True or report.get('probe_manifest_sha256')!=mhash or report.get('source_kind') not in ('vst3','synthetic_fixture'): raise ValueError('Incomplete/incompatible capture campaign')
    selected=report['selected']; rows=report['results']; ids={e['id']:e for e in m['entries']}
    if not selected or len(set(selected))!=len(selected) or [r['id'] for r in rows]!=selected or not set(selected)<=set(ids): raise ValueError('Invalid capture selection')
    verified=[];identity=None
    for r in rows:
        e=ids[r['id']]; cap,wet=check_capture(x.captures,e,m,report['source_kind'],report['settings'],report['block_size'])
        if r['status']!='captured' or sha(child(child(x.captures,e['id']),'capture.json'))!=r['capture_sha256'] or sha(wet)!=r['wet_sha256']: raise ValueError('Campaign evidence hash mismatch')
        ident=(cap['plugin'],cap['plugin_files'],cap['loaded_parameter_snapshot'],cap['applied_parameter_snapshot'])
        if identity is None: identity=ident
        if ident!=identity: raise ValueError('Inconsistent capture identity')
        verified.append((e,wet))
    x.directory.mkdir();results=[]
    for e,wet in verified:
        try:
            cmd=[x.rea,e['kind'],'--input',child(x.probes,e['dry']),'--output',wet,'--latency',x.latency]
            if e['kind']=='audio-measure':cmd+=['--tone-hz',1000,'--start',m['sample_rate'],'--frames',m['sample_rate']]
            else:cmd+=['--plan',child(x.probes,e['plan'])]
            result=run(cmd,x.timeout)
            if result['input']['sha256']!=e['dry_sha256'] or result['output']['sha256']!=sha(wet): raise ValueError('Measurement hash mismatch')
            dest=child(x.directory,e['id']+'.json');save(dest,result);results.append({'id':e['id'],'status':'measured','sha256':sha(dest)})
        except Exception as err:results.append({'id':e['id'],'status':'failed','error':str(err)});break
    ok=len(results)==len(verified) and all(r['status']=='measured' for r in results)
    summary={'schema':'rea.audio-suite.analysis.v0.6','source_kind':report['source_kind'],'probe_manifest_sha256':mhash,'campaign_sha256':sha(child(x.captures,'campaign.json')),'explicit_latency_samples':x.latency,'complete':ok,'results':results,'notes':'No automatic alignment or claim of plugin equivalence.'};save(x.directory/'summary.json',summary);print(json.dumps(summary));return 0 if ok else 1
if __name__=='__main__':
    try:sys.exit(main())
    except Exception as e:print('REA audio-suite: '+str(e),file=sys.stderr);sys.exit(1)
