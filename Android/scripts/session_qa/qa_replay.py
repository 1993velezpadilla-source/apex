#!/usr/bin/env python3
"""Measure one or two APKs on a disposable 4 GiB English Android 13 AVD.

Run qa_replay.py --apk /private/app.apk [--candidate /private/new.apk] --session /private/session.apexzip
                 --out /private/metrics.json [--repo .]
Only the bounded, aggregate metrics in --out may leave the disposable runner.
Use Python 3.10+, adb, qa_audio.py and ffmpeg. Use a fresh, disposable emulator with the instrumented QA APK.
"""
from __future__ import annotations
import argparse
import hashlib
import json
import math
import os
from pathlib import Path, PurePosixPath
import re
import secrets
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import wave
import xml.etree.ElementTree as ET
import zipfile

sys.dont_write_bytecode = True
pkg = 'com.xziel.apex.mobileportrait'
clock = time.monotonic
end = None
report = {'schema': 8, 'runs': []}


class ProbeError(Exception):
    pass


def require(ok, code):
    if not ok:
        raise ProbeError(code)


def error_code(e):
    return str(e) if isinstance(e, ProbeError) else type(e).__name__


def checkpoint():
    tmp = args.out.with_suffix('.part-' + secrets.token_hex(4))
    tmp.write_text(json.dumps(report, indent=2, allow_nan=False) + '\n')
    tmp.replace(args.out)


def stage(row, what):
    row['stage'] = what
    checkpoint()
    print('QA', row.get('run', 0), what, flush=True)


def elapsed(start):
    return round(clock() - start, 3)


def number(text, pattern):
    m = re.search(pattern, text, flags=re.I | re.M)
    return int(m[1]) if m else None


def sha(path):
    h = hashlib.sha256()
    with path.open('rb') as src:
        for block in iter(lambda: src.read(1 << 20), b''):
            h.update(block)
    return h.digest()


def documents(source, peak):
    """Keep original intact. Change just the start cursor for the overlap trial."""
    with zipfile.ZipFile(source) as z:
        names = z.namelist()
        require(len(set(names)) == len(names) <= 4096, 'ambiguous_members')
        require(sum(f.file_size for f in z.infolist()) < 2**31, 'oversize_input')
        for name in names:
            p = PurePosixPath(name.replace('\\', '/'))
            require(not p.is_absolute() and '..' not in p.parts, 'unsafe_member')
        require(z.getinfo('project.dawproj').file_size < (32 << 20), 'oversize_xml')
        xml = z.read('project.dawproj')
        root = ET.fromstring(xml)
        require(root.tag == 'DAWProject', 'project_format')
        rate = int(float(root.get('projectSampleRate')))
        clips = root.findall('./Clips/AudioClip')
        tracks = root.findall('./Tracks/Track')
        sources = {c.get('sourceFile') for c in clips}
        require(sources and sources.issubset(names), 'audio_missing')
        active = [c for c in clips if c.get('muted', '0') == '0']
        spans = [(int(c.get('startPosition')), int(c.get('length'))) for c in active]
        peak_count, first = max((sum(a <= t < a+b for a,b in spans), -t) for t,d in spans)
        # Start at the reported position. The busiest region follows 9 seconds later.
        cursor = round(72.110 * rate)
        require(cursor < -first < cursor + 14 * rate, 'unexpected_window')
        orig = int(root.find('Transport').get('position'))
        edited, count = re.subn(rb'(<Transport\s[^>]*?\bposition=")\d+(")',
                                lambda m:m[1]+str(cursor).encode()+m[2], xml)
        require(count == 1, 'position_edit')
        verify = ET.fromstring(edited)
        require(verify.find('Transport').get('position') == str(cursor), 'position_missing')
        verify.find('Transport').set('position', str(orig))
        require(ET.tostring(verify) == ET.tostring(root), 'unexpected_edit')
        with zipfile.ZipFile(peak, 'w') as out:
            for info in z.infolist():
                if info.filename == 'project.dawproj':
                    out.writestr('project.dawproj', edited)
                else:
                    with z.open(info) as a, out.open(info.filename,'w') as b:
                        shutil.copyfileobj(a, b, 1 << 20)
        with zipfile.ZipFile(peak) as v:
            require(v.namelist() == names and v.testzip() is None, 'variant_integrity')
            require(all(i.filename == 'project.dawproj' or
                        (i.CRC, i.file_size) == (v.getinfo(i.filename).CRC, v.getinfo(i.filename).file_size)
                        for i in z.infolist()), 'changed_assets')
        return dict(tracks=len(tracks), clips=len(clips), decoded=len(sources), sample_rate=rate,
                    positions_s=[round(orig/rate, 4),round(cursor/rate,4)], peak_overlap=peak_count,
                    first_overlap_s=round(-first/rate,4), variant_position_only=True)


def adb(*cmd, binary=False, timeout=None, optional=False):
    timeout = timeout or 35
    if end is not None:
        remaining = end-clock()
        require(remaining>0, 'trial_timeout')
        timeout = min(remaining, timeout)
    try:
        cp = subprocess.run(['adb', *map(str,cmd)], capture_output=True, timeout=timeout)
        if cp.returncode and not optional:
            raise ProbeError('adb_command')
        data = cp.stdout if not cp.returncode else b''
    except subprocess.TimeoutExpired:
        if not optional:
            raise ProbeError('adb_timeout') from None
        data = b''
    return data if binary else data.decode(errors='replace').strip()


def shell(*cmd, **kw):
    return adb('shell', *cmd, **kw)


def meminfo():
    m = shell('dumpsys','meminfo',pkg,optional=True)
    return dict(pss_kib=number(m,r'TOTAL PSS:\s*(\d+)') or number(m,r'^\s*TOTAL\s+(\d+)'),
                swap_pss_kib=number(m,r'TOTAL SWAP PSS:\s*(\d+)'),
                rss_kib=number(m,r'TOTAL RSS:\s*(\d+)'),
                native_heap_pss_kib=number(m,r'^\s*Native Heap:?\s+(\d+)'),
                java_heap_pss_kib=number(m,r'^\s*Java Heap:\s+(\d+)'),
                available_kib=number(shell('cat','/proc/meminfo',optional=True), r'MemAvailable:\s*(\d+)'))


def health(pid):
    events = adb('logcat','-b','events','-d','-s','am_anr:I','am_crash:I',optional=True)
    crashes = adb('logcat','-b','crash','-d',optional=True)
    return dict(alive_same_pid=pid in shell('pidof',pkg,optional=True).split(),
                anr=any(pkg in s and 'am_anr' in s for s in events.splitlines()),
                crash=pkg in crashes or any(pkg in s and 'am_crash' in s for s in events.splitlines()))


def ui_nodes():
    shell('rm','-f',dump,optional=True)
    shell('uiautomator','dump',dump,optional=True,timeout=18)
    try:
        return list(ET.fromstring(shell('cat',dump,optional=True)).iter('node'))
    except ET.ParseError:
        return []


def tap(row, reason, x, y):
    row.setdefault('taps',[]).append(dict(action=reason,x=int(x),y=int(y)))
    shell('input','tap',int(x),int(y))


def tap_label(ui,row,reason,*labels):
    for label in labels:
        for item in ui:
            if item.get('enabled') == 'false': continue
            if label.lower() not in (item.get(k,'').lower() for k in ('text','content-desc','resource-id')):
                continue
            coords = list(map(int,re.findall(r'\d+',item.get('bounds',''))))
            if len(coords) == 4:
                a,b,c,d=coords
                if c>a and d>b:
                    tap(row,reason,(a+c)//2,(b+d)//2)
                    return True
    return False


def focus():
    # The full window dump can prepend a stale launcher focus from LAST ANR.
    rows = shell('dumpsys','window','displays',optional=True).splitlines()
    line = next((v for v in rows if 'mCurrentFocus=' in v), '')
    if 'documentsui' in line.lower(): return 'documents'
    if 'not responding' in line.lower() or 'error:' in line.lower(): return 'system_dialog'
    if pkg+'/' in line: return 'app'
    if 'systemui' in line: return 'system_ui'
    if 'launcher' in line: return 'launcher'
    return 'other'


def choose(remote_name,row,pid):
    deadline = min(end-50,clock()+108)
    seen = opened = False
    last = ''
    step = 0
    density = re.findall(r'\d+', shell('wm','density'))
    scale = int(density[-1])/160 if density else 2.75
    w,h = row['size']
    while clock()<deadline:
        ui = ui_nodes()
        if any('documentsui' in n.get('package','').lower() for n in ui):
            screen='documents'
        elif any(n.get('package')==pkg for n in ui):
            screen='app'
        else:
            screen=focus()
        row['node_count']=len(ui)
        if screen!=last:
            stage(row,screen)
            last=screen
        trigger = lambda reason,*labels:tap_label(ui,row,reason,*labels)
        if trigger('wait','Wait') or trigger('immersive','Got it') or trigger('permission','While using the app','Allow'):
            stage(row,'system_dialog')
        elif screen=='documents':
            if not seen:
                deadline=min(end-50,clock()+90)
                seen=True
            stage(row,'document_list')
            picked=clock()
            if trigger('select_document',remote_name,remote_name.removesuffix('.apexzip')):
                return picked
            if not trigger('downloads','Downloads'):
                trigger('roots','Show roots','Show navigation drawer','Open navigation drawer',
                        'com.google.android.documentsui:id/roots_button','com.android.documentsui:id/roots_button')
        elif screen=='app' and not seen:
            if trigger('recovery','Discard Recovery','Open Without Saving'):
                stage(row,'recovery')
            elif trigger('browse','Browse Files'):
                stage(row,'project_picker')
            elif trigger('open','Open Project'):
                opened=True
                stage(row,'startup_panel')
            else:
                if opened or step%3==1:
                    # ProjectBrowser.h action footer.
                    width=min(w-32*scale,660*scale)
                    tap(row,'browse_fallback',round(w/2-width/3),round(h/2+min(h/2-6*scale,320*scale)-28*scale))
                    opened=False
                elif step%3==0:
                    tap(row,'open_fallback',w//2,round(h*.54))
                else:
                    shell('input','keycombination','KEYCODE_CTRL_LEFT','KEYCODE_O',optional=True)
                step+=1
        elif not pid in shell('pidof',pkg,optional=True).split():
            raise ProbeError('lost_at_picker')
        elif seen and screen=='app':
            logs = projectlog(pid)
            if 'preparing sources=' in logs or 'restore=' in logs:
                return clock()
        time.sleep(.8)
    raise ProbeError('document_not_found' if seen else 'picker_not_opened')


def projectlog(pid):
    return adb('logcat','-d','--pid='+pid,'-s','APEX_PROJECT_OPEN:I',optional=True)


def frame_numbers(pid,tag,pattern):
    """Only accept a complete numeric message from this launch's process and tag."""
    if not re.fullmatch(r'[1-9][0-9]*',pid):
        return None
    logs=adb('logcat','-b','main','-d','--pid='+pid,'-v','raw','-s',tag+':I',
             optional=True,timeout=5)
    for line in reversed(logs.splitlines()):
        match=re.fullmatch(pattern,line)
        if match:
            return tuple(map(int,match.groups()))
    return None


def frame_profile(pid):
    values=frame_numbers(pid,'APEX_FRAME_PROFILE',r'compact=([01]) direct=([01])')
    if values is not None:
        return dict(compact=values[0],direct=values[1])
    return None


def frame_cost(pid):
    return frame_numbers(pid,'APEX_FRAME_COST',
                         r'frames=([0-9]{1,9}) direct=([0-9]{1,9}) pixels=([0-9]{1,16})')


def frame_cost_delta(first,last):
    # These cumulative samples are emitted every 15 frames. They are approximate
    # boundary deltas, not a second FPS measurement. Skip gaps and counter resets.
    if first is None or last is None or first[1]>first[0] or last[1]>last[0]:
        return None
    frames,direct,pixels=(b-a for a,b in zip(first,last))
    if frames>0 and 0<=direct<=frames and pixels>=0:
        return dict(frames=frames,direct=direct,pixels=pixels)
    return None


def restore(row,picked,pid):
    next_check=0
    while clock()<end-45:
        logs=projectlog(pid)
        if 'preparing_s' not in row:
            count=number(logs,r'preparing sources=(\d+)')
            if count is not None:
                row.update(preparing_s=elapsed(picked),preparing_sources=count)
                stage(row,'preparing')
        m = re.search(r'restore=(\w+) tracks=(\d+) clips=(\d+) decoded=(\d+)',logs)
        if m:
            row.update(restore_s=elapsed(picked), restored=m[1]=='ready',
                       **dict(zip(('tracks','clips','decoded'),map(int,m.groups()[1:]))))
            require(row['restored'],'restore_failed')
            require(all(row[k]==report['session'][k] for k in ('tracks','clips','decoded')),'counts_mismatch')
            stage(row,'restored')
            return
        if clock()>next_check:
            require(pid in shell('pidof',pkg,optional=True).split(),'lost_during_restore')
            row.setdefault('loading_memory',[]).append(meminfo())
            checkpoint()
            next_check=clock()+9
        time.sleep(.5)
    raise ProbeError('restore_timeout')


def frame():
    data=adb('exec-out','screencap',binary=True,optional=True,timeout=12)
    if len(data)<16:
        return None
    w,h,fmt=struct.unpack_from('<III',data)
    off=len(data)-4*w*h
    if not (w>0 and h>w and off in (12,16) and fmt in (1,2)):
        return None
    return w,h,memoryview(data)[off:]


def markers(im):
    # Use both the playhead and the fixed cyan time readout. The playhead can
    # be outside the viewport after opening or during automatic follow.
    if im is None: return None,False,None
    w,h,pixels=im
    def pink(x,y):
        at=4*(y*w+x)
        r,g,b=pixels[at:at+3]
        return r>155 and g<95 and 58<b<178 and r>g+90
    rows=range(h//4,h*4//5,max(1,h//65))
    candidates=[]
    left=0
    cols=[0]*(w+1)
    for x in range(w//5,w+1):
        if x<w:
            cols[x]=sum(pink(x,y) for y in rows)
        if cols[x]>=len(rows)*.46: continue
        if 1<=x-left<=max(8,w//73):
            candidates.append((max(cols[left:x]),(x+left-1)//2))
        left=x+1
    x=max(candidates)[1] if candidates else None
    lit=sum(pink(xx,y) for xx in range(int(w*.457),int(w*.543)) for y in range(int(h*.88),int(h*.964)))>w*w*.00016
    mask=set()
    # The first 16% of the display contains APEX's two-line clock on Pixel 6.
    for y in range(int(h*.080),int(h*.159)):
        for xx in range(w//4):
            at=4*(y*w+xx)
            r,g,b=pixels[at:at+3]
            if r<90 and g>110 and b>168 and b>r+80:
                mask.add(y*w+xx)
    return x,lit,(mask if len(mask)>w*w*.0002 else None)


def changed(mask,other):
    return mask is not None and other is not None and len(mask ^ other)>max(20,len(mask)//18)


class AudioProbe:
    """Collect the AVD's PCM stream in RAM. No video encoder or GPU readback."""
    def __init__(self):
        import grpc
        import emulator_controller_pb2 as emu
        roots = [Path(os.environ['XDG_RUNTIME_DIR']),Path('/run/user')/str(os.getuid()),
                 Path.home()/'.android',Path('/tmp')/('android-'+os.environ['USER'])]
        token = None
        for folder in roots:
            for path in folder.glob('avd/running/pid*.ini'):
                values = dict(line.split('=',1) for line in path.read_text().splitlines() if '=' in line)
                values = {k.strip():v.strip() for k,v in values.items()}
                if values.get('grpc.port')=='8554' and values.get('grpc.token'):
                    token=values['grpc.token']
                    break
            if token: break
        require(token,'missing_local_receiver')
        self.data = bytearray()
        self.fail = None
        self.channel = grpc.insecure_channel('127.0.0.1:8554')
        rpc = self.channel.unary_stream('/android.emulation.control.EmulatorController/streamAudio',
                request_serializer=emu.AudioFormat.SerializeToString,
                response_deserializer=emu.AudioPacket.FromString)
        fmt=emu.AudioFormat(samplingRate=48000,channels=emu.AudioFormat.Stereo,format=emu.AudioFormat.AUD_FMT_S16)
        self.calls=rpc(fmt,metadata=(('authorization','Bearer '+token),),timeout=75)
        def receive():
            try:
                for packet in self.calls:
                    self.data.extend(packet.audio)
                    if len(self.data)>70*192000: break
            except grpc.RpcError as exc:
                if exc.code()!=grpc.StatusCode.CANCELLED:
                    self.fail=exc.code().name
        self.worker=threading.Thread(target=receive,daemon=True)
        self.worker.start()

    def finish(self):
        import qa_audio
        self.calls.cancel()
        self.worker.join(3)
        self.channel.close()
        result = dict(source='avd_pcm',audio_decoded=False,steady_signal=None,error=self.fail,
                      duration_s=round(len(self.data)/192000,3))
        if len(self.data)>=6*192000:
            with tempfile.TemporaryDirectory() as folder:
                path=Path(folder)/'probe.wav'
                with wave.open(str(path),'wb') as wav:
                    wav.setparams((2,2,48000,0,'NONE','NONE'))
                    wav.writeframes(self.data)
                result.update(qa_audio._signal(path))
            # All-zero PCM frames avoid mistaking low-volume passages for digital silence.
            frames=memoryview(self.data)[2*192000:-2*192000].cast('I')
            edges=[n for n in (next((i for i,v in enumerate(seq) if v),None)
                                for seq in (frames,reversed(frames))) if n is not None]
            if len(edges)==2:
                silent=0
                gaps=[]
                for value in frames[edges[0]:len(frames)-edges[1]]:
                    if not value:
                        silent+=1
                    else:
                        if silent>=480: gaps.append(silent)
                        silent=0
                result.update(zero_spans_10ms=len(gaps),max_zero_ms=round(max(gaps,default=0)/48,2),
                              total_zero_ms=round(sum(gaps)/48,2))
        return result


def control():
    stage(report,'audio_control')
    probe=AudioProbe()
    time.sleep(1.2)
    out=shell('CLASSPATH=/data/local/tmp/control.jar app_process /system/bin SignalCheck',optional=True,timeout=28)
    time.sleep(1.2)
    report['control']=dict(frames=number(out,r'control_frames=(\d+)'),
                           underruns=number(out,r'control_underruns=(\d+)'),output=probe.finish())
    checkpoint()


def continuity(metrics,output):
    """Keep measurable delivery deficits separate from the transport smoke test."""
    deficit=metrics.get('audioflinger_underrun_ms')
    interval=metrics.get('measurement_s')
    gaps=output.get('zero_spans_10ms')
    result=dict(missing_percent=None, status='unconfirmed')
    if deficit is not None and interval and interval>0:
        result['missing_percent']=round(deficit/(10*interval),4)
        if gaps is not None and output.get('steady_signal') and not output.get('error'):
            result['status']='interruptions_observed' if deficit or gaps else 'none_observed'
    return result


def seed_timing(row):
    """Bootstrap the app's own timing file before importing any media."""
    require(shell('getprop','ro.kernel.qemu')=='1' or shell('getprop','ro.boot.qemu')=='1','avd_only')
    adb('logcat','-c')
    shell('am','start','-W','-n',pkg+'/.ApexImmersiveActivity',
          '--es','apex_scene','playback','--es','apex_test_graphics','Auto',
          '--es','apex_test_rate','48000','--es','apex_renderer','optimized-canvas',timeout=60)
    until=clock()+25
    while clock()<until:
        if '02 creating' in adb('logcat','-d','-v','raw','-s','APEX_ANDROID_BOOT:I',optional=True):
            row['seed_boot']=True
            break
        time.sleep(.4)
    shell('am','force-stop',pkg)
    row['requested_rate']=48000
    require(row.get('seed_boot'),'seed_unconfirmed')


def transport(row,pid):
    import qa_audio
    stage(row,'ready_for_play')
    before=markers(frame())
    row['before_play_x']=before[0]
    row['clock_detected']=before[2] is not None
    shell('dumpsys','gfxinfo',pkg,'reset',optional=True)
    stage(row,'idle')
    idle=qa_audio.snapshot(adb,pid)
    time.sleep(10)
    row['paused_metrics']=qa_audio.summarize(idle,qa_audio.snapshot(adb,pid))
    shell('dumpsys','gfxinfo',pkg,'reset',optional=True)
    capture=AudioProbe()
    try:
        time.sleep(.6)
        shell('input','keyevent','KEYCODE_SPACE')
        start=clock()
        stage(row,'play_command')
        first=qa_audio.snapshot(adb,pid)
        cost_start=frame_cost(pid)
        # No adb polling, screenshots or memory reads between boundaries.
        time.sleep(args.seconds)
        middle=qa_audio.snapshot(adb,pid)
        row['stationary']=qa_audio.summarize(first,middle)
        # Vertical swipes on the track strip, away
        # from control buttons. No edits, screenshots or dumps in the loop.
        stage(row,'scroll')
        until=clock()+14
        n=0
        while clock()<until:
            a,b=(1560,895) if n%2==0 else (895,1560)
            shell('input','swipe',82,a,82,b,600)
            n+=1
            time.sleep(.20)
        row['swipes_sent']=n
        last=qa_audio.snapshot(adb,pid)
        row['scroll']=qa_audio.summarize(middle,last)
        row['metrics']=qa_audio.summarize(first,last)
        row['playing_s']=elapsed(start)
        cost=frame_cost_delta(cost_start,frame_cost(pid))
        if cost is not None:
            row['frame_cost_delta']=cost
    finally:
        row['audio_output']=capture.finish()
    row['continuity']=continuity(row['metrics'],row['audio_output'])
    # A single in-play sample, outside the PCM and CPU measurement window.
    row['playing_memory_after_capture']=meminfo()
    x=markers(frame())
    time.sleep(1.0)
    y=markers(frame())
    row['visible_advance']=x[1] and y[1] and (changed(x[2],y[2]) or (
        x[0] is not None and y[0] is not None and abs(y[0]-x[0])>1))
    stage(row,'stop_command')
    shell('input','keyevent','KEYCODE_SPACE')
    time.sleep(1.8)
    a=markers(frame())
    time.sleep(1.4)
    b=markers(frame())
    row['after_stop_x']=[a[0],b[0]]
    row['visible_stop']=row['visible_advance'] and not a[1] and not b[1] and (
        (bool(a[2] and b[2]) and not changed(a[2],b[2])) or
        (a[0] is not None and b[0] is not None and abs(a[0]-b[0])<=1))
    row['stopped_memory']=meminfo()
    # Allow only the two numeric device reports. Read outside audio measurement.
    row['queue_open']=frame_numbers(pid,'APEX_QUEUE',
        r'open burst=([0-9]+) capacity=([0-9]+) queue=([0-9]+) standard=([01])')
    row['queue_retry']=frame_numbers(pid,'APEX_QUEUE',r'retry target=([0-9]+) queue=([0-9]+)')
    # Collect numeric grants without reporting any raw Android metrics or IDs.
    raw=shell('dumpsys','media.metrics',optional=True)
    sizes=[]
    for line in raw.splitlines():
        if ('setbuffersize' in line.lower() and
            re.search(r'\bpid\s*[=:]\s*'+str(pid)+r'\b',line,re.I)):
            length=number(line,r'bufferSizeFrames\s*[=:]\s*(\d+)')
            if length and 0 < length <= 16384: sizes.append(length)
    row['observed_output_sizes']=sizes[-8:]
    stage(row,'transport_measured')


def exercise(row,source,token):
    global end
    end=clock()+540
    name=token+'.apexzip'
    remote='/sdcard/Download/'+name
    pid='absent'
    try:
        stage(row,'transfer')
        shell('am','force-stop',pkg)
        adb('logcat','-b','main','-b','events','-b','crash','-c')
        adb('push',source,remote,timeout=100)
        require(shell('stat','-c','%s',remote)==str(source.stat().st_size),'transfer_size')
        shell('am','broadcast','-a','android.intent.action.MEDIA_SCANNER_SCAN_FILE','-d','file://'+remote,optional=True)
        stage(row,'launch')
        start=clock()
        response=shell('am','start','-W','-n',pkg+'/.ApexImmersiveActivity',timeout=90)
        require('Error:' not in response,'launch_failed')
        row['launch_s']=elapsed(start)
        time.sleep(3)
        pids=shell('pidof',pkg,optional=True).split()
        require(pids and pids[0].isdigit(),'app_not_running')
        pid=pids[0]
        until=clock()+22
        while clock()<until:
            text=adb('logcat','-d','--pid='+pid,'-v','raw','APEX_ANDROID_BOOT:I','*:S',optional=True)
            if 'mounted window=' in text:
                row['mounted_s']=elapsed(start)
                time.sleep(1.5)
                break
            time.sleep(.8)
        row['startup_memory']=meminfo()
        stage(row,'find_picker')
        picked=choose(name,row,pid)
        row['selection_s']=elapsed(start)
        stage(row,'document_selected')
        restore(row,picked,pid)
        time.sleep(4)
        row['ready_memory']=meminfo()
        row['ready_focus']=focus()
        row['frame_profile']=frame_profile(pid)
        transport(row,pid)
    except Exception as exc:
        row['error']=error_code(exc)
    finally:
        end=None
        try:
            if pid.isdigit():
                messages=adb('logcat','-b','main','-b','crash','-d','--pid='+pid,'-v','raw',optional=True)
                row['destroyed_mutex_diagnostics']=messages.count('pthread_mutex_lock called on a destroyed mutex')
            row['final_focus']=focus()
            row['health']=health(pid)
            shell('am','force-stop',pkg,optional=True)
            shell('rm','-f',remote,dump,optional=True)
            row['document_removed']=shell('test ! -e '+remote+' && test ! -e '+dump+' && echo clean',optional=True)=='clean'
        except Exception as exc:
            row['cleanup_error']=error_code(exc)
    healthy=row.get('health')==dict(alive_same_pid=True,anr=False,crash=False)
    row['status']='failed'
    if healthy and row.get('restored') and row.get('document_removed') and 'error' not in row and not row.get('destroyed_mutex_diagnostics'):
        row['status']='transport_unconfirmed'
        if row.get('visible_stop'):
            row['status']='passed' if row['audio_output'].get('steady_signal') else 'signal_unconfirmed'
            if row['status']=='passed' and row.get('frame_profile') is None:
                row['status']='profile_unconfirmed'
    checkpoint()


def configure():
    require(any(shell('getprop',s)=='1' for s in ('ro.kernel.qemu','ro.boot.qemu')),'requires_emulator')
    require(shell('getprop','sys.boot_completed')=='1','incomplete_boot')
    api=int(shell('getprop','ro.build.version.sdk'))
    arch=shell('getprop','ro.product.cpu.abi')
    cores=int(shell('nproc'))
    ram=number(shell('cat','/proc/meminfo'),r'^MemTotal:\s*(\d+)')
    # MemTotal excludes memory reserved by the kernel. Reject a smaller AVD.
    requested=int(os.environ.get('QA_CORES','2'))
    require(requested in (2,4) and arch=='x86_64' and api==33 and cores==requested and ram and 3584*1024<=ram<=4096*1024,'emulator_profile')
    report['profile']=dict(configured_mib=4096,guest_visible_kib=ram,api=api,arch='x86_64',cores=cores)
    require('package:'+pkg not in shell('pm','list','packages').splitlines(),'existing_installation')

    report['apk_sha256']={}
    for build,apk in (('candidate',args.apk),):
        if apk is None: continue
        with zipfile.ZipFile(apk) as z:
            z.getinfo('lib/x86_64/libjuce_jni.so')
        report['apk_sha256'][build]=sha(apk).hex()
    require(len(set(report['apk_sha256'].values()))==len(report['apk_sha256']),'duplicate_apk')
    shell('input','keyevent','KEYCODE_WAKEUP')
    shell('wm','dismiss-keyguard')
    shell('settings','put','secure','immersive_mode_confirmations','confirmed')
    shell('wm','fixed-to-user-rotation','enabled',optional=True)
    shell('wm','user-rotation','lock','0')
    shell('mkdir','-p','/sdcard/Download')
    size=re.findall(r'(\d+)x(\d+)',shell('wm','size'))
    report['profile']['size']=list(map(int,size[-1]))
    require(report['profile']['size'][1]>report['profile']['size'][0],'portrait_required')


def fx_variants(reference):
    """Only modify the saved bypass bit of each chosen insert on a disposable copy."""
    paths={'original':reference}
    with zipfile.ZipFile(reference) as source:
        raw=source.read('project.dawproj')
        for case,live,bus in [('live_off',True,False),('bus_off',False,True),('both_off',True,True)]:
            root=ET.fromstring(raw)
            changes=[]
            for track in root.iter('TrackPlugins'):
                for slot in track.iter('Slot'):
                    is_live=slot.find('Description').get('fileOrIdentifier')=='APEX::LiveTuneV3'
                    if slot.get('bypassed')=='0' and ((is_live and live) or (not is_live and bus and track.get('trackId')=='TRK_20')):
                        changes.append(slot.get('pluginInstanceId'))
                        slot.set('bypassed','1')
            require(len(changes)==16*live+4*bus,'insert_count')
            require(len(set(changes))==len(changes),'duplicate_insert')
            changed=raw
            for instance in changes:
                pattern=rb'<Slot\b[^>]*?pluginInstanceId="'+re.escape(instance.encode())+rb'"[^>]*>'
                changed,count=re.subn(pattern,lambda m:m[0].replace(b'bypassed="0"',b'bypassed="1"'),changed)
                require(count==1,'insert_id')
            require(ET.tostring(ET.fromstring(changed))==ET.tostring(root),'unexpected_edits')
            paths[case]=reference.with_name(case+'.apexzip')
            with zipfile.ZipFile(paths[case],'w') as out:
                for item in source.infolist():
                    if item.filename=='project.dawproj':
                        out.writestr(item.filename,changed)
                    else:
                        with source.open(item) as a, out.open(item.filename,'w') as b:
                            shutil.copyfileobj(a,b,1<<20)
            with zipfile.ZipFile(paths[case]) as v:
                require(v.testzip() is None and v.namelist()==source.namelist(), 'variant_integrity')
                require(all(i.filename=='project.dawproj' or (i.CRC,i.file_size)==(v.getinfo(i.filename).CRC,v.getinfo(i.filename).file_size)
                            for i in source.infolist()),'changed_media')
    return paths


def main():
    global args,dump
    parser=argparse.ArgumentParser()
    parser.add_argument('--apk',type=Path,required=True)
    parser.add_argument('--candidate',type=Path)
    parser.add_argument('--session',type=Path,required=True)
    parser.add_argument('--out',type=Path,required=True)
    parser.add_argument('--serial')
    parser.add_argument('--repo',type=Path)
    parser.add_argument('--seconds',type=float,default=15)
    args=parser.parse_args()
    if any(args.out.resolve()==p.resolve() for p in (args.apk,args.candidate,args.session) if p): return 1
    if args.serial: os.environ['ANDROID_SERIAL']=args.serial
    os.umask(0o077)
    args.out.parent.mkdir(exist_ok=True,parents=True)
    dump='/data/local/tmp/Test'+secrets.token_hex(4)+'.xml'
    installed=False
    original=None
    try:
        import qa_audio
        require(12<=args.seconds<=40,'duration')
        stage(report,'inspect')
        original=sha(args.session)
        with tempfile.TemporaryDirectory() as tmp:
            peak=Path(tmp)/'second.apexzip'
            report['session']=documents(args.session,peak)
            stage(report,'profile')
            configure()
            control()
            stage(report,'trials')
            size=report['profile']['size']
            density=int(re.findall(r'\d+',shell('wm','density'))[-1])
            require(size==[1080,2400] and density==420,'unexpected_native_size')
            variants=fx_variants(peak)
            trials=('original','live_off','both_off','bus_off','original')
            for index,variant in enumerate(trials):
                build='candidate'
                source=variants[variant]
                if installed:
                    require('Success' in adb('uninstall',pkg,timeout=90),'uninstall_failed')
                    installed=False
                apk=args.apk
                require('Success' in adb('install','-g',apk,timeout=190),'install_failed')
                installed=True
                require(size==list(map(int,re.findall(r'(\d+)x(\d+)',shell('wm','size'))[-1]))
                        and density==int(re.findall(r'\d+',shell('wm','density'))[-1]),'display_mismatch')
                row=dict(run=index+1,status='running',build=build,
                         warmup=(index==0),variant=variant,
                         position_s=report['session']['positions_s'][1],
                         size=size,density=density)
                report['runs'].append(row)
                stage(row,'configure_qa_audio')
                seed_timing(row)
                exercise(row,source,'QA'+secrets.token_hex(3))
    except Exception as e:
        report['error']=error_code(e)
    finally:
        if installed:
            report['removed_app']='Success' in adb('uninstall',pkg,optional=True,timeout=90)
        if original and args.session.is_file(): report['original_unchanged']=sha(args.session)==original
    report['status']='failed'
    code=1
    if ('error' not in report and report.get('removed_app') and report.get('original_unchanged')
            and len(report['runs'])==len(trials) and all(r['status']!='failed' for r in report['runs'])):
        code=0 if all(r['status']=='passed' for r in report['runs']) else 2
        report['status']='passed' if not code else 'partial'
    stage(report,'complete')
    return code


if __name__=='__main__':
    sys.exit(main())
