#!/usr/bin/env python3
"""REA audio render bridge; plugin execution delegated to Pedalboard's VST3 host.
Only authorized, locally installed plugins. Never bypass licensing.
"""
import argparse, hashlib, json, pathlib, platform, struct, sys, time, math

def digest(p):
    h=hashlib.sha256()
    with p.open('rb') as f:
        for b in iter(lambda:f.read(1024*1024), b''): h.update(b)
    return h.hexdigest()

def plugin_manifest(p):
    if p.is_file(): return [{'path':p.name,'sha256':digest(p)}]
    return [{'path':f.relative_to(p).as_posix(),'sha256':digest(f)} for f in sorted(p.rglob('*')) if f.is_file()]

def wave_write(p, data, rate):
    ch, frames=data.shape; b=data.T.astype('<f4',copy=False).tobytes(); n=len(b)
    if n>0xffffffff-36: raise ValueError('Output exceeds RIFF limit')
    with p.open('xb') as f:
        f.write(struct.pack('<4sI4s4sIHHIIHH4sI',b'RIFF',36+n,b'WAVE',b'fmt ',16,3,ch,rate,rate*ch*4,ch*4,32,b'data',n)); f.write(b)

def main():
    p=argparse.ArgumentParser(description=__doc__)
    g=p.add_mutually_exclusive_group(required=True);g.add_argument('--plugin',type=pathlib.Path);g.add_argument('--fixture-gain-db',type=float,help='Synthetic test only, not a VST3')
    p.add_argument('--input',required=True,type=pathlib.Path);p.add_argument('--directory',required=True,type=pathlib.Path);p.add_argument('--settings',type=pathlib.Path,help='JSON object of Pedalboard parameter names to values; omitted means loaded defaults');p.add_argument('--plugin-name');p.add_argument('--block-size',type=int,default=512);p.add_argument('--tail-seconds',type=float,default=1.0);p.add_argument('--initialization-timeout',type=float,default=30.0)
    a=p.parse_args()
    import numpy as np, soundfile as sf, pedalboard as pb
    if not 16<=a.block_size<=8192 or not math.isfinite(a.tail_seconds) or not 0<=a.tail_seconds<=60 or not math.isfinite(a.initialization_timeout) or not 1<=a.initialization_timeout<=120: raise ValueError('Invalid block size, tail or initialization timeout')
    if a.directory.exists(): raise ValueError('Output directory already exists')
    if a.fixture_gain_db is not None and (not math.isfinite(a.fixture_gain_db) or a.settings or a.plugin_name): raise ValueError('Fixture cannot accept plugin settings or name')
    source=a.input.resolve(strict=True); info=sf.info(source)
    if info.format not in ('WAV','WAVEX') or info.samplerate not in (44100,48000) or info.channels not in (1,2) or not 2<info.frames<=info.samplerate*180: raise ValueError('Expected mono/stereo WAV, 44.1/48 kHz, 3 frames to 180 seconds')
    x,rate=sf.read(source,dtype='float32',always_2d=True); x=np.ascontiguousarray(x.T)
    if not np.isfinite(x).all(): raise ValueError('Non-finite input')
    settings={}
    if a.settings:
        settings=json.loads(a.settings.read_text(encoding='utf-8'))
        if not isinstance(settings,dict) or any(not isinstance(k,str) or type(v) not in (str,int,float,bool) or isinstance(v,float) and not math.isfinite(v) for k,v in settings.items()): raise ValueError('Invalid settings object')
    manifest=[]; params={}; applied={}; identity={}; latency=None
    if a.plugin:
        target=a.plugin.resolve(strict=True)
        if target.suffix.lower()!='.vst3': raise ValueError('Expected VST3 file or bundle')
        if target.is_file():
            with target.open('rb') as f: magic=f.read(4)
            if magic[:2]==b'MZ' and platform.system()!='Windows': raise ValueError('Windows VST3 requires a Windows host; not executed')
        manifest=plugin_manifest(target)
        load_target=target
        if target.is_dir():
            inner=sorted((target/'Contents'/'x86_64-win').glob('*.vst3'))
            if len(inner)==1: load_target=inner[0]
        fx=pb.load_plugin(str(load_target),plugin_name=a.plugin_name,initialization_timeout=a.initialization_timeout)
        if not fx.is_effect or fx.is_instrument: raise ValueError('Only audio effects are supported')
        identity={'name':fx.name,'version':fx.version,'manufacturer':fx.manufacturer_name,'identifier':fx.identifier}
        def snapshot():
            return {k:{'name':v.name,'raw_value':float(v.raw_value)} for k,v in fx.parameters.items()}
        params=snapshot()
        for k,v in settings.items():
            if k not in fx.parameters: raise ValueError('Unknown parameter: '+k)
            setattr(fx,k,v)
        applied=snapshot()
    else:
        fx=pb.Gain(gain_db=a.fixture_gain_db);identity={'name':'Pedalboard Gain synthetic fixture','gain_db':a.fixture_gain_db}
    tail=round(rate*a.tail_seconds); audio=np.pad(x,((0,0),(0,tail))) if tail else x
    start=time.monotonic(); y=np.asarray(fx.process(audio,rate,buffer_size=a.block_size,reset=True),dtype=np.float32); elapsed=time.monotonic()-start
    if y.ndim==1: y=y.reshape(1,-1)
    if y.ndim!=2 or y.shape[0]!=x.shape[0] or y.shape[1]<x.shape[1] or y.shape[1]>audio.shape[1] or not np.isfinite(y).all(): raise ValueError('Invalid channel count, incomplete render, or nonfinite output; increase tail if needed')
    if a.plugin:
        latency=int(fx.reported_latency_samples)
        if manifest!=plugin_manifest(target): raise ValueError('Plugin files changed during render')
    a.directory.mkdir(); wet=a.directory/'wet.wav'; wave_write(wet,y,rate)
    report={'schema':'rea.audio-render.v0.5','source_kind':'vst3' if a.plugin else 'synthetic_fixture','platform':platform.platform(),'python':platform.python_version(),'pedalboard':pb.__version__,'numpy':np.__version__,'soundfile':sf.__version__,'plugin':identity,'plugin_files':manifest,'input_sha256':digest(source),'output_sha256':digest(wet),'sample_rate':rate,'channels':x.shape[0],'input_frames':x.shape[1],'submitted_frames':audio.shape[1],'output_frames':y.shape[1],'tail_requested_frames':tail,'block_size':a.block_size,'reported_plugin_latency_samples':latency,'alignment':'host managed; verify independently before passing latency to analysis; no manual trim or normalization','requested_settings':settings,'loaded_parameter_snapshot':params,'applied_parameter_snapshot':applied,'elapsed_seconds':elapsed,'notes':'Fresh instance per invocation. Host default is not proof of factory preset; verify authorization and preset. No realtime/UI measurement.'}
    with (a.directory/'capture.json').open('x',encoding='utf-8') as f: json.dump(report,f,indent=2,allow_nan=False);f.write('\n')
    print(json.dumps({'schema':report['schema'],'directory':str(a.directory),'source_kind':report['source_kind'],'output_frames':report['output_frames']}))
if __name__=='__main__':
    try: main()
    except Exception as e: print(f'REA audio-render: {e}',file=sys.stderr);sys.exit(1)
