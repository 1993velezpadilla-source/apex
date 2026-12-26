"""CI only. Disposable blank AVD, synthetic sine, never open an existing project."""
import array
import hashlib
import json
import math
import os
import re
import struct
import subprocess
import threading
import time
from pathlib import Path

pkg = 'com.xziel.apex.mobileportrait'


def adb(*args, binary=False, timeout=30):
    data=subprocess.run(['adb', *args],capture_output=True,check=True,timeout=timeout).stdout
    return data if binary else data.decode('utf-8','replace').strip()


def shell(*args):
    return adb('shell',*args)


def check(value, reason):
    if not value:
        raise ValueError(reason)


def sample_wav(data):
    """Check the actual finalized RIFF container, then analyze one input channel."""
    check(data[:4]==b'RIFF' and data[8:12]==b'WAVE','header')
    check(struct.unpack_from('<I',data,4)[0]+8==len(data),'open_or_incomplete')
    pos=12
    fmt=body=None
    while pos+8<=len(data):
        tag,n=struct.unpack_from('<4sI',data,pos)
        pos+=8
        check(pos+n<=len(data),'truncated_chunk')
        if tag==b'fmt ':
            fmt=struct.unpack_from('<HHIIHH',data,pos)
        if tag==b'data':
            body=data[pos:pos+n]
        pos+=n+n%2
    check(fmt and body,'absent_pcm')
    kind,channels,rate,_,stride,bits=fmt
    check(rate==48000 and channels in [1,2] and bits in [16,24,32],'format')
    check(len(body)%stride==0 and stride*8==channels*bits,'stride')
    frames=len(body)//stride
    check(rate*6<frames<rate*110,'duration')
    out={'rate':rate,'channels':channels,'bits':bits,'frames':frames,'valid_riff':True}
    if kind not in (1,3):
        return out
    d=bits//8
    x=array.array('f')
    for i in range(2*rate*stride,len(body)-2*rate*stride,stride):
        v=struct.unpack_from('<f',body,i)[0] if kind==3 else int.from_bytes(body[i:i+d],'little',signed=True)/2**(bits-1)
        check(math.isfinite(v),'nonfinite')
        x.append(v)
    # 1 kHz at 48 kHz. Compare power at that frequency to broadband power.
    cs=[math.cos(2*math.pi*j/48) for j in range(48)]
    sn=[math.sin(2*math.pi*j/48) for j in range(48)]
    w=480
    active=tone=0
    zero=longest=count=silent=0
    for v in x:
        if abs(v)<=1e-6:
            zero+=1
        else:
            if zero>=w:
                longest=max(longest,zero)
                count+=1
                silent+=zero
            zero=0
    if zero>=w:
        longest=max(longest,zero)
        count+=1
        silent+=zero
    for j in range(len(x)//w):
        chunk=x[j*w:(j+1)*w]
        energy=sum(v*v for v in chunk)
        if energy>w*1e-6:
            active+=1
            real=sum(v*cs[k%48] for k,v in enumerate(chunk))
            imag=sum(v*sn[k%48] for k,v in enumerate(chunk))
            tone+=2*(real**2+imag**2)>.70*w*energy
    out.update(windows=len(x)//w,active=active,tone=tone,zeros_10ms=count,
               longest_zero_ms=round(longest/48,2),zero_ms=round(silent/48,2))
    return out


def inject(stop,stats):
    import grpc
    import emulator_controller_pb2 as emu
    try:
        roots=[Path(os.environ['XDG_RUNTIME_DIR']),Path('/run/user')/str(os.getuid()),
               Path.home()/'.android',Path('/tmp')/('android-'+os.environ['USER'])]
        token=None
        for root in roots:
            for f in root.glob('avd/running/pid*.ini'):
                meta=dict(t.split('=',1) for t in f.read_text().splitlines() if '=' in t)
                meta={k.strip():v.strip() for k,v in meta.items()}
                if meta.get('grpc.port')=='8554' and meta.get('grpc.token'):
                    token=meta['grpc.token']
                    break
            if token: break
        check(token,'missing_receiver')
        fmt=emu.AudioFormat(samplingRate=48000,channels=emu.AudioFormat.Mono,format=emu.AudioFormat.AUD_FMT_S16)
        chunk=struct.pack('<960h',*(round(4000*math.sin(2*math.pi*i/48)) for i in range(960)))
        def packets():
            n=0
            tick=time.monotonic()
            while not stop.is_set() and n<4800:
                yield emu.AudioPacket(format=fmt,audio=chunk)
                n+=1
                stats['packets']=n
                stop.wait(max(0,tick+n*.020-time.monotonic()))
        with grpc.insecure_channel('127.0.0.1:8554') as conn:
            call=conn.stream_unary('/android.emulation.control.EmulatorController/injectAudio',
                 request_serializer=emu.AudioPacket.SerializeToString,response_deserializer=lambda _: None)
            call(packets(),metadata=(('authorization','Bearer '+token),),timeout=105)
            stats['ok']=True
    except grpc.RpcError as exc:
        stats['rpc']=exc.code().name
    except Exception as exc:
        stats['status']=type(exc).__name__


def exercise(path,row):
    check('Success' in adb('install','-g',str(path),timeout=120),'install')
    stop=threading.Event()
    row['injection']={}
    worker=threading.Thread(target=inject,args=(stop,row['injection']),daemon=True)
    try:
        adb('logcat','-c')
        worker.start()
        shell('am','start','-W','-n',pkg+'/.ApexImmersiveActivity',
              '--es','apex_renderer','optimized-canvas','--es','apex_scene','recording',
              '--ez','apex_precise_arranger_damage','true')
        for _ in range(48):
            log=adb('logcat','-d','-v','raw','APEX_UI_BENCH:I','*:S')
            if 'READY ' in log: break
            time.sleep(.5)
        check('READY ' in log,'did_not_arm')
        # Let the real gesture benchmark finish before pressing Stop.
        time.sleep(39)
        for _ in range(24):
            log=adb('logcat','-d','-v','raw','APEX_UI_BENCH:I','*:S')
            if 'RESULT ' in log: break
            time.sleep(.75)
        row['finished_gestures']='RESULT ' in log
        # Use the portrait transport Stop button. A focused edit control
        # can consume the space key after a pinch or a vertical gesture.
        check('1080x2400' in shell('wm','size'),'unexpected_screen')
        shell('input','tap','690','2226')
        time.sleep(3)
        stop.set()
        worker.join(5)
        row['alive']=bool(shell('pidof',pkg))
        base='/data/user/0/'+pkg+'/.temp/apex-ui-recording/Recordings'
        files=shell('ls','-1',base).splitlines()
        files=[f for f in files if re.fullmatch(r'rec_[a-zA-Z0-9{}_\-]+\.wav',f)]
        check(len(files)==1,'take_count')
        name=base+'/'+files[0]
        for attempt in range(3):
            data=adb('exec-out','cat',name,binary=True)
            time.sleep(1)
            size=int(shell('stat','-c','%s',name))
            row.setdefault('read_windows',[]).append((len(data),size))
            if size==len(data) and len(data)>8 and struct.unpack_from('<I',data,4)[0]+8==len(data):
                break
            if size>len(data):
                shell('input','tap','690','2226')
            time.sleep(2)
        check(len(data)==size,'take_not_closed')
        row['wav']=sample_wav(data)
        runtime=adb('logcat','-d','-v','raw')
        row['late_pcm_messages']=runtime.count('pcm_read was late')
        row['status']='complete'
    finally:
        stop.set()
        if worker.is_alive(): worker.join(5)
        row['uninstalled']='Success' in adb('uninstall',pkg,timeout=60)


def main():
    check(os.environ.get('GITHUB_ACTIONS')=='true' and os.environ.get('RUNNER_ENVIRONMENT')=='github-hosted','ci')
    check(os.environ.get('ANDROID_SERIAL')=='emulator-5554' and adb('emu','avd','name').splitlines()[0]=='apex_take_ci','avd')
    check(shell('getprop','ro.kernel.qemu')=='1' or shell('getprop','ro.boot.qemu')=='1','emulator')
    check(shell('getprop','ro.debuggable')=='1' and shell('getprop','ro.build.version.sdk')=='33','debug_image')
    check('package:'+pkg not in shell('pm','list','packages').splitlines(),'existing_install')
    root=Path(os.environ['RUNNER_TEMP'])
    out=root/'metrics.json'
    report={'rows':[],'cores':int(shell('nproc')),'ram_kib':int(re.search(r'MemTotal:\s*(\d+)',shell('cat','/proc/meminfo'))[1])}
    check(report['cores']==2 and 3584*1024<=report['ram_kib']<=4096*1024,'profile')
    # Only on the blank CI userdebug emulator created in this job. Read only
    # this app's synthetic take, after Stop. Never mount a private session.
    adb('root')
    adb('wait-for-device')
    check(shell('id','-u')=='0','debug_adb')
    paths={'baseline':root/'qa/preview.apk','candidate':root/'qa/new.apk'}
    order=['baseline','candidate','candidate','baseline'] if paths['candidate'].exists() else ['baseline']
    for name in order:
        row={'build':name}
        report['rows'].append(row)
        print('Disposable take',len(report['rows']),name,flush=True)
        try:
            check(hashlib.sha256(paths[name].read_bytes()).hexdigest()==os.environ[name.upper()+'_SHA256'],'binary')
            exercise(paths[name],row)
        except Exception as exc:
            row['error']=str(exc) if isinstance(exc, ValueError) and str(exc) in (
                'format','duration','take_count','header','open_or_incomplete','stride','take_not_closed',
                'truncated_chunk','absent_pcm','did_not_arm','nonfinite') else type(exc).__name__
        out.write_text(json.dumps(report,indent=2))
    check(all(r.get('uninstalled') and r.get('status')=='complete' for r in report['rows']),'verification')


if __name__=='__main__':
    main()
