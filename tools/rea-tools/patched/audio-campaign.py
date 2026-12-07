#!/usr/bin/env python3
"""REA one-command dual-rate capture; no activation or license bypass."""
import argparse, json, pathlib, platform, shutil, subprocess, sys, hashlib
P=pathlib.Path
ROOT=P(__file__).resolve().parent

def sha(p):
    h=hashlib.sha256()
    with p.open('rb') as f:
        for b in iter(lambda:f.read(1048576),b''): h.update(b)
    return h.hexdigest()

def main():
    p=argparse.ArgumentParser(description=__doc__)
    p.add_argument('--directory',required=True,type=P)
    g=p.add_mutually_exclusive_group(required=True);g.add_argument('--plugin',type=P);g.add_argument('--fixture',action='store_true')
    p.add_argument('--node',type=P,help='Node 22+ executable; default: bundled Node or PATH')
    p.add_argument('--profile',choices=['all','eq','compressor'],default='all')
    p.add_argument('--channels',type=int,choices=[1,2],default=2)
    p.add_argument('--settings',type=P);p.add_argument('--plugin-name')
    p.add_argument('--block-size',type=int,default=512);p.add_argument('--tail-seconds',type=float,default=1)
    p.add_argument('--timeout',type=int,default=120)
    a=p.parse_args()
    if a.fixture and (a.settings or a.plugin_name): p.error('Fixture cannot accept plugin options')
    if not 16<=a.block_size<=8192 or not 0<=a.tail_seconds<=60 or not 1<=a.timeout<=600: p.error('Invalid block size, tail or timeout')
    if a.plugin: a.plugin=a.plugin.resolve(strict=True)
    if a.settings: a.settings=a.settings.resolve(strict=True)
    bundled=ROOT.parent.parent/'runtime'/'node-win-x64'/'node.exe'
    if not bundled.is_file(): bundled=ROOT.parent.parent/'runtime'/'node'/'bin'/'node'
    node=str(a.node.resolve(strict=True)) if a.node else str(bundled) if bundled.is_file() else shutil.which('node')
    if not node: p.error('Node.js 22+ required')
    v=subprocess.run([node,'--version'],capture_output=True,text=True,check=True,timeout=15).stdout.strip()
    if int(v.lstrip('v').split('.')[0])<22: p.error('Node.js 22+ required')
    out=a.directory.resolve();out.mkdir(parents=False,exist_ok=False)
    report={'schema':'rea.audio-campaign.v0.8','platform':platform.platform(),'source_kind':'synthetic_fixture' if a.fixture else 'vst3','profile':a.profile,'channels':a.channels,'node_version':v,'rates':[], 'complete':False,'windows_vst3_verified':False,'limitations':'Fresh instance per probe; loaded settings are not proof of factory preset. Capture only, no latency alignment or sonic equivalence claim.'}
    def step(name,cmd,timeout):
        try:
            r=subprocess.run(list(map(str,cmd)),capture_output=True,text=True,timeout=timeout)
            (out/(name+'.log')).write_text(r.stdout+'\n'+r.stderr,encoding='utf-8')
            if r.returncode: raise RuntimeError(f'{name} failed (exit {r.returncode}); see log')
        except subprocess.TimeoutExpired as e:
            (out/(name+'.log')).write_text(str(e),encoding='utf-8');raise RuntimeError(name+' timed out') from e
    def load(path):return json.loads(path.read_text(encoding='utf-8'))
    try:
        cmd=[sys.executable,ROOT/'audio-host-check.py','--directory',out/'host','--channels',a.channels,'--timeout',a.timeout]
        if a.plugin: cmd+=['--require-windows','--plugin',a.plugin]
        if a.plugin_name: cmd+=['--plugin-name',a.plugin_name]
        step('host',cmd,4*a.timeout+60)
        h=load(out/'host'/'host-check.json');report['host_report_sha256']=sha(out/'host'/'host-check.json')
        if not h['synthetic_ready'] or (a.plugin and not h['windows_vst3_verified']):raise RuntimeError('Host readiness gate did not pass')
        report['windows_vst3_verified']=bool(a.plugin and h['windows_vst3_verified'])
        for rate in (44100,48000):
            dry=out/f'dry-{rate}';wet=out/f'capture-{rate}'
            step(f'probes-{rate}',[node,ROOT/'audio-probes.mjs','--directory',dry,'--rate',rate,'--channels',a.channels],90)
            cmd=[sys.executable,ROOT/'audio-suite.py','capture','--probes',dry,'--directory',wet,'--block-size',a.block_size,'--tail-seconds',a.tail_seconds,'--timeout',a.timeout]
            cmd+=['--fixture-gain-db','-6'] if a.fixture else ['--plugin',a.plugin]
            if a.plugin_name: cmd+=['--plugin-name',a.plugin_name]
            if a.settings: cmd+=['--settings',a.settings]
            if a.profile=='eq':cmd+=['--only','response-36','response-18','response-6']
            if a.profile=='compressor':cmd+=['--only','level-ladder','recovery-1s','recovery-10s','harmonic-36','harmonic-18','harmonic-6']
            step(f'capture-{rate}',cmd,10*a.timeout+60)
            c=load(wet/'campaign.json')
            if c['complete'] is not True or c['source_kind']!=report['source_kind'] or c['probe_manifest_sha256']!=sha(dry/'manifest.json'):raise RuntimeError('Campaign provenance mismatch')
            report['rates'].append({'sample_rate':rate,'probe_manifest_sha256':sha(dry/'manifest.json'),'campaign_sha256':sha(wet/'campaign.json'),'captures':len(c['results'])})
        report['complete']=True
    except Exception as e: report['error']=str(e)
    finally:
        with (out/'campaign-index.json').open('x',encoding='utf-8') as f:json.dump(report,f,indent=2,allow_nan=False);f.write('\n')
        print(json.dumps(report))
    return 0 if report['complete'] else 1
if __name__=='__main__':sys.exit(main())
