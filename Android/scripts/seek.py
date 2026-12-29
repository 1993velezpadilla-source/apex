"""Exercise live seeks using generated test tones on a disposable Android emulator."""
import io
import json
from PIL import Image
import sys
import array
import math
import hashlib
import os
import re
from pathlib import Path
import subprocess
import time
import wave
import xml.etree.ElementTree as ET
import zipfile

from test_project_cold_open import adb, nodes, tap_node, projectlog, screenshot, wait

APP = 'com.xziel.apex.mobileportrait'
OUT = Path("results")
RATE = 48000
TEST = "LiteBench.apexzip"
node = ET.SubElement
WIDTH = int(sys.argv[1]) if len(sys.argv)>1 else 9
assert WIDTH in (8,9,21)
# Generated curve with seven active bands plus HPF and a bell. It comes
# from test controls on a newly created instance, never a saved user file.
SYNTHETIC_G10 = "ZzEwc3RhdGUAASF2ZXJzaW9uAAEFAQMAAABnMTAuaW5wdXQAAQkEAAAAAAAA4D9nMTAuYmFuZDMxAAEJBAAAAEDherQ/ZzEwLmJhbmQ2MwABCQQAAAAA16PgP2cxMC5iYW5kMTI1AAEJBAAAACCF6+E/ZzEwLmJhbmQyNTAAAQkEAAAAAAAA4D9nMTAuYmFuZDUwMAABCQQAAAAAAADgP2cxMC5iYW5kMWsAAQkEAAAAAAAA4D9nMTAuYmFuZDJrAAEJBAAAAGC4HuU/ZzEwLmJhbmQ0awABCQQAAACgcD3qP2cxMC5iYW5kOGsAAQkEAAAAIK5H6T9nMTAuYmFuZDE2awABCQQAAADgehTuP2cxMC5vdXRwdXQAAQkEAAAAwMzM5D9nMTAuYW5hbG9nAAEJBAAAAAAAAAAAZzEwLnF1YWxpdHkAAQkEAAAAAAAAAABnMTAuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmhwZgABCQQAAADA9SjMP2cxMC5scGYAAQkEAAAAAAAA8D9nMTAuYmVsbDEuZW5hYmxlZAABCQQAAAAAAADwP2cxMC5iZWxsMS5mcmVxAAEJBAAAAADXo+g/ZzEwLmJlbGwxLmdhaW4AAQkEAAAAoHA96j9nMTAuYmVsbDEucQABCQQAAACA61HYP2cxMC5iZWxsMi5lbmFibGVkAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmZyZXEAAQkEAAAAAAAA4D9nMTAuYmVsbDIuZ2FpbgABCQQAAAAAAADgP2cxMC5iZWxsMi5xAAEJBAAAAMCMmNg/ZzEwLmJlbGwzLmVuYWJsZWQAAQkEAAAAAAAAAABnMTAuYmVsbDMuZnJlcQABCQQAAAAAAADgP2cxMC5iZWxsMy5nYWluAAEJBAAAAAAAAOA/ZzEwLmJlbGwzLnEAAQkEAAAAwIyY2D9nMTAuYmVsbDEuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmJ5cGFzcwABCQQAAAAAAAAAAGcxMC5iZWxsMy5ieXBhc3MAAQkEAAAAAAAAAAAA"



def package(variant):
    assert variant == "all"
    # Test-only audio and FX defaults. Do not embed any user projects.
    data = io.BytesIO()
    with wave.open(data, "wb") as w:
        w.setparams((2, 2, RATE, 0, 'NONE', 'not compressed'))
        # Use a smoothly modulated signal and avoid jumps across
        # whole-second edits. All sources are dual mono as recorded in Lite.
        block = array.array('h')
        for i in range(48 * RATE):
            t = i / RATE
            phase = 2 * math.pi * 162 * t + 75 * math.sin(2 * math.pi * t / 12) + 1.8 * math.sin(2 * math.pi * 5 * t)
            v = int(500 * math.sin(phase) + 130 * math.sin(phase * 2) + 42 * math.sin(phase * 3))
            # Smooth 7 kHz bursts at 1 Hz to exercise the detector after the bus stack.
            v += int(2350 * math.sin(2 * math.pi * 7000 * t) * math.sin(math.pi * t)**18)
            block.extend((v, v))
        if sys.byteorder != 'little':
            block.byteswap()
        w.writeframes(block.tobytes())
    audio = data.getvalue()
    checksum = 14695981039346656037
    for b in audio:
        checksum = ((checksum ^ b) * 1099511628211) & 0xffffffffffffffff
    src = "Media/0/calibration.wav"
    manifest = ET.Element("APEXPackage", version="1")
    node(manifest, "Asset", path=src, size=str(len(audio)), checksum=f"{checksum:x}")
    doc = ET.Element("DAWProject", version="10", name="LiteBench", projectSampleRate="48000")
    tracks, clips = node(doc, "Tracks"), node(doc, "Clips")
    graph = node(doc, "RoutingGraph")
    nodes, connections = node(graph, "Nodes"), node(graph, "Connections")
    chains = node(doc, "PluginChains")

    def route(t, title, kind, tr, to=None):
        node(nodes, 'RoutingNode', id=t, name=title, type=kind, trackId=tr, channelCount="2", active="1")
        if to:
            node(connections, 'Connection', id='RC_'+t[3:], source=t, dest=to, type='0', gain='1.0', active='1', bypassed='0')

    route("master", "Master", "3", "master")
    voice = [('Live Tune V3', 'LiveTuneV3', 1096043571)]
    bus = [('G10','G10',4665648),('Preamp','Preamp',1096306768),('Bloom Chorus','BloomChorus',1096303171),('Opto 2A','Opto2A',1330655809)]
    bus.extend([
       ('Halo Wide','HaloWide',0x41584857),('Flux Flanger','FluxFlanger',0x41584646),
       ('De-click','DeClick',0x41584443),('Bubblegum Limiter','BubblegumLimiter',0x42474c4d),
       ('Precision C','PrecisionC3',0x41504333),('Precision G','PrecisionG',0x41504754),
       ('De-Esser','DeEsser',0x41584453),('Bubblegum Delay','BubblegumDelay',0x41504459),
       ('Reverie Reverb','ReverieReverb',0x52565231),('Genesis','Genesis',0x4158474e),
       ('Crest Repair','CrestRepair',0x41584352),('Still Voice','StillVoice',0x41585356),
       ('Room Lift','RoomLift',0x4158524c),('Auto Key','AutoKey',0x41584b59),
       ('Prism EQ','ParametricEQ',0x504551), voice[0], ('Vocal Tune','VocalTune',0x4176546e)])
    assert len(set(x[2] for x in bus))==21
    bus=bus[:WIDTH]
    for i,t in enumerate([19]+list(range(1,19)),1):
        ident = 'TRK_'+str(t)
        title = 'Vocal Bus' if t == 19 else 'Source '+str(t)
        node(tracks,"Track", id=ident, name=title, role='2' if t==19 else '0', index=str(i-1), volume='0.6', pan='0', hasPlugins='1')
        route('RN_'+str(t), title, '1' if t==19 else '0', ident, 'master' if t in (1,19) else 'RN_19')
        chain = node(node(chains,"TrackPlugins",trackId=ident),"PluginChain",chainOutputMixNormalized="1.0")
        for i,(name,plugin,uid) in enumerate(bus if t == 19 else voice):
            count = '1' if plugin=='LiveTuneV3' else '2'
            slot = node(chain, 'Slot', index=str(i), bypassed=str(int(t<=2)), slotMixNormalized='1.0',slotMixBypass='0',executionMode='in_process')
            node(slot,'Description',identitySchemaVersion='2',name='APEX '+name,descriptiveName='APEX '+name,
                 pluginFormatName='APEX Native',manufacturerName='APEX',fileOrIdentifier='APEX::'+plugin,
                 uniqueId=str(uid),deprecatedUid=str(uid),isInstrument='0',numInputChannels=count,numOutputChannels=count)
            node(slot, 'Layout',mainInputChannels=count,mainOutputChannels=count)
            if plugin=='G10':
                node(slot,'State',data=SYNTHETIC_G10)
    node(node(tracks,"MasterTrack"),"Track",id="master",name="Master")
    # Three minutes of generated calibration material. Vary the number
    # of overlapping vocals and force a ten-voice stack for eight seconds.
    parts=[]
    for i,voices in enumerate((2,3,4,3,4,2)):
        parts.append((1,i*30,30,0))
        for lane in range(voices):
            parts.append((3+lane,i*30,30,lane+1))
    for lane in range(6):
        parts.append((7+lane,81,8,5+lane))
    assert len(parts)==30
    for i, (track,start,length,offset) in enumerate(parts):
        node(clips,"AudioClip",id='CLP_'+str(i+1),trackID='TRK_'+str(track),
             name="Test "+str(i+1), sourceFile=src, type="0", startPosition=str(start*RATE),
             sourceOffset=str(offset*RATE),length=str(length*RATE),muted="0")
    with zipfile.ZipFile(TEST, "w", compression=zipfile.ZIP_DEFLATED) as archive:
        archive.writestr("manifest.xml", ET.tostring(manifest))
        archive.writestr("project.dawproj",ET.tostring(doc))
        archive.writestr(src,audio)


def shell(*args):
    return adb("shell",*args)


def record(path, name, *args):
    data=shell(*args)
    (path/name).write_text(data)
    return data


def await_picker(path):
    def snapshot():
        # UIAutomator can return a null root while DocumentsUI starts.
        # Never reuse an old XML tree after an Activity switch.
        shell("rm", "-f", "/data/local/tmp/apex-cold-window.xml")
        try:
            row = nodes()
        except (subprocess.CalledProcessError,subprocess.TimeoutExpired):
            return []
        if any("pixel launcher isn" in n.get("text","").lower() for n in row):
            assert tap_node(row,"Close app") or tap_node(row,"Wait")
            time.sleep(4)
            return []
        return row
    def ready():
        # The JUCE canvas has no accessibility nodes on some API 33
        # images. Require its actual launch or projects panel before taps.
        focus=shell("dumpsys","window","windows")
        current=[line for line in focus.splitlines() if "mCurrentFocus=" in line]
        if any("documentsui" in v.lower() for v in current):
            return True
        screenshot(path/"pending.png")
        pic=Image.open(path/"pending.png").convert("RGB")
        assert pic.size == (720,1500)
        if any("launcher" in v.lower() and ("Not Responding" in v or "ANR" in v) for v in current):
            if min(pic.getpixel((530,760))) > 190:
                shell("input","tap","230","770")
                time.sleep(4)
                return False
        # A modal white warning covers the two action targets.
        if min(pic.getpixel((530,760))) > 190:
            snapshot()
            time.sleep(2)
            return False
        def near(pt,rgb):
            return max(abs(a-b) for a,b in zip(pic.getpixel(pt),rgb))<=4
        button = [y for y in range(1220,1430) if near((100,y),(43,42,60)) and near((240,y),(43,42,60))]
        if len(button)>20 and near((500,667),(17,19,30)):
            pic.save(path/"projects.png")
            shell("input","tap","144",str(button[len(button)//2]))
            time.sleep(3)
            return True
        if near((500,600),(71,36,56)) and near((360,775),(37,40,51)):
            pic.save(path/"startup.png")
            shell("input","tap","360","775")
            time.sleep(2)
        return False
    wait(ready,90,"project picker after launcher")
    def pick():
        row=snapshot()
        if tap_node(row,TEST):
            time.sleep(3)
            if 'restore=' in projectlog():
                return True
            active=shell('dumpsys','window','windows')
            if any('mCurrentFocus=' in line and 'documentsui' in line.lower() for line in active.splitlines()):
                screenshot(path/"picker-retry.png")
                return False
            return True
        if not tap_node(row,"Downloads"):
            tap_node(row,"Show roots") or tap_node(row,"Show navigation drawer")
        return False
    wait(pick,80,"test project")


def run(turn, folder):
    path=OUT/f"{turn}-{folder}"
    path.mkdir()
    apk,=Path('new').rglob('*.apk')
    (path/"package.txt").write_text(apk.name)
    (path/"digest.txt").write_text(hashlib.sha256(apk.read_bytes()).hexdigest())
    (path/"test-hash.txt").write_text(hashlib.sha256(zipfile.ZipFile(TEST).read("project.dawproj")).hexdigest())
    adb("push",TEST,"/sdcard/Download/"+TEST)
    shell("am","broadcast","-a","android.intent.action.MEDIA_SCANNER_SCAN_FILE","-d","file:///sdcard/Download/"+TEST)
    aapt=Path(os.environ["ANDROID_HOME"])/"build-tools/35.0.0/aapt"
    info=subprocess.check_output([aapt,"dump","badging",apk],text=True)
    assert "package: name='"+APP+"'" in info and "native-code: 'x86_64'" in info
    assert 'Success' in adb('install','--no-incremental','-g',str(apk))
    shell("wm","user-rotation","lock","0")
    adb("logcat","-c")
    shell("am","start","-W","-n",APP+"/.ApexImmersiveActivity","--es","apex_scene","seek-probe")
    time.sleep(9)
    screenshot(path/"launch.png")
    try:
        await_picker(path)
        def loaded():
            if "restore=" in projectlog():
                return True
            if any('mCurrentFocus=' in line and 'documentsui' in line.lower() for line in shell('dumpsys','window','windows').splitlines()):
                await_picker(path)
            time.sleep(1.5)
            return False
        wait(loaded,75,"project load")
        assert re.search(r"restore=ready tracks=19 clips=30 decoded=[1-9]",projectlog()),projectlog()
    finally:
        print(projectlog(),flush=True)
        (path/"restore.log").write_text(projectlog())
        screenshot(path/"opened.png")
    time.sleep(4)
    screenshot(path/"ready.png")
    slots=adb('logcat','-d')
    (path/"host.log").write_text('\n'.join(s for s in slots.splitlines() if any(k in s for k in ('APEX-SC-BUS','APEX_PLUGIN','APEX_PROJECT','APEX Lite','APEX::','APEX-PLUGIN'))))
    pid = shell("pidof",APP)
    assert pid.isdigit(), pid

    if '--prefix' in sys.argv:
        return paired(path,pid,int(sys.argv[sys.argv.index('--prefix')+1]))
    if '--fx' in sys.argv:
        return exercise_fx(path, pid)

    def events():
        data = adb('logcat','-d','-s','APEX_SEEK:I')
        (path/'seek.log').write_text(data)
        return decode(data)

    def flinger(label):
        data = record(path,label+'-flinger.txt','dumpsys','media.audio_flinger')
        return active_device(data,pid)

    def playing():
        rows = events()
        return rows and rows[-1]['cursor'] > RATE * 4 and rows[-1]

    results = []
    try:
        shell("input","tap","355","1365")
        wait(playing,20,"four seconds of live device output")
        before = flinger('start')
        print('Playback started', before, flush=True)
        for index,x in enumerate([570,None,655,None,390,None]*2,1):
            # Wait until the old location would be unmistakable after a
            # dropped seek. Never retry a tap. Never pause or press play again.
            prior = wait(playing,15,"playback approaching next jump")
            command = 'skip' if x is None else 'ruler'
            point = (255,1365) if x is None else (x,275)
            label = f'{index:02d}-{command}'
            shell("input","tap",str(point[0]),str(point[1]))

            def after():
                rows = [e for e in events() if e['epoch'] > prior['epoch']]
                return (len(rows)>=3 and rows[-1]['ms']-rows[0]['ms']>=650
                        and rows[-1]['callbacks']-rows[0]['callbacks']>=3 and rows)

            rows = wait(after,9,label+" advancing audio clock on first tap")
            screenshot(path/(label+'.png'))
            score(prior,rows,x)
            result = dict(command=command, tap=point, prior=prior, first=rows[0], last=rows[-1])
            results.append(result)
            print(label, result, flush=True)
            (path/"actions.json").write_text(json.dumps(results,indent=2))
        end = flinger('end')
        assert end['id']==before['id'] and end['server']>before['server'], (before,end)
        assert shell("pidof",APP)==pid, "APEX process restarted"
        print("12/12 single taps during uninterrupted playback. Android audio output",end,flush=True)
    finally:
        screenshot(path/"last.png")
        events()
        (path/"device.log").write_text(adb('logcat','-d','-s','APEX_SEEK:I','APEX_PROFILE:I','AndroidRuntime:E','ActivityManager:E'))
        record(path,"memory.txt","dumpsys","meminfo",APP)
    shell("input","tap","460","1365")


def active_device(text,pid):
    # Android 13 active playback track. Record capture rows use another
    # layout. AudioFlinger counters establish hardware service progress,
    # not the absence of glitches or an acoustic waveform comparison.
    for line in text.splitlines():
        fields=line.split()
        if 'yes' not in fields or pid not in fields or fields.index('yes')==0:
            continue
        row=fields[fields.index('yes')-1:]
        if len(row)>=23 and row[2]==pid and row[5]=='A' and row[9]==str(RATE):
            return dict(id=row[0],pid=pid,server=int(row[17],16),underruns=int(row[21]))
    raise RuntimeError("No active Android audio output for APEX")


def decode(data):
    result=[]
    for line in data.splitlines():
        if "APEX_SEEK" in line and "epoch=" in line:
            row={k:int(v) for k,v in re.findall(r'(\w+)=(-?\d+)',line)}
            if row['playing']:
                result.append(row)
    return result


def score(prior,rows,x):
    first,last=rows[0],rows[-1]
    target=first['target']
    assert all(e['epoch']==prior['epoch']+1 and e['target']==target and e['rate']==RATE
               for e in rows), rows
    if x is None:
        assert target==0, first
    else:
        # Project default zoom 100 logical pixels / s at 2x display scale.
        assert abs(target/RATE - (x-218)/200) < .18, first
    assert 0 <= first['cursor']-target < RATE*1.25, (prior,first)
    assert last['cursor']>first['cursor'] and last['plugin']>target, rows
    assert abs(last['plugin']-last['cursor']) < RATE*.15, last
    assert last['cursor'] < prior['cursor'], (prior,last)
    assert all(a['cursor']<=b['cursor'] for a,b in zip(rows,rows[1:])), rows
    assert abs((last['cursor']-first['cursor'])/RATE-(last['ms']-first['ms'])/1000) < .4, rows


def paired(path,pid,prefix):
    assert prefix in (2,6) and WIDTH == 8
    from profiles import menu_rows
    def tap(x,y):
        shell("input","tap",str(x),str(y))
        time.sleep(1.2)
    def screen(name):
        file=path/(name+'.png')
        screenshot(file)
        return Image.open(file).convert('RGB')
    def checklog():
        s=adb('logcat','-d','-s','APEX_FREEZE:I','APEX_PROFILE:I')
        (path/'freeze.log').write_text(s)
        return s
    def flake(im,active=False):
        # Locate the separate snowflake hit target by its face and stroke.
        # Work in real screenshot pixels, tolerating the status-bar offset.
        from collections import Counter
        import statistics
        ice=(114,232,255)
        def near(q,c):
            return abs(q[0]-c[0])<8 and abs(q[1]-c[1])<8 and abs(q[2]-c[2])<8
        points=[(x,y) for y in range(260,820,2) for x in range(245,700,2) if near(im.getpixel((x,y)),ice)]
        if not points:return None
        bins=Counter((x//20,y//20) for x,y in points)
        for (bx,by),k in bins.most_common(12):
            group=[(x,y) for x,y in points if abs(x-(bx*20+10))<=48 and abs(y-(by*20+10))<=44]
            if len(group)<10:continue
            x=round(statistics.median(pt[0] for pt in group))
            y=round(statistics.median(pt[1] for pt in group))
            borders=[im.getpixel((x+dx,y+dy)) for dx in (-27,27) for dy in range(-13,14,3)]
            if active and sum(near(q,ice) for q in borders)>10: return x,y
            if not active and sum(near(q,(19,35,56)) or near(q,(22,56,78)) for q in borders)>10:return x,y
        return None
    def panel():
        tap(358,1452)
        time.sleep(1)

    def snapshot_audio(tag):
        now=time.monotonic()
        record(path,tag+'-flinger.txt','dumpsys','media.audio_flinger')
        if shell('id','-u')=='0': record(path,tag+'-cpu.txt','cat','/proc/'+pid+'/stat')
        return now
    def play(key):
        screen(key+'-before')
        t0=snapshot_audio(key+'-zero')
        shell("input","tap","355","1365")
        times=[]
        for sec in (3,30,60,81,90,100):
            time.sleep(max(0,sec-(time.monotonic()-t0)))
            now=snapshot_audio(key+'-'+str(sec))
            times.append(round(now-t0,3))
        (path/(key+'-times.txt')).write_text(str(times))
        screen(key+'-end')
        record(path,key+'-ram.txt','dumpsys','meminfo',APP)
        tap(460,1365)
        tap(255,1365)
        screen(key+'-stopped')
        print("played",key,times,flush=True)
        assert shell('pidof',APP)==pid

    def partial():
        panel()
        ready=screen('all-active')
        snow=flake(ready)
        assert snow
        if prefix==6:
            # Scroll to the bottom of the eight-insert rack. The last power
            # button belongs to FX8, two row heights below FX6.
            for i in range(3):
                shell("input","swipe","248","841","248","420","380")
                time.sleep(1.8)
            im=screen("bottom")
            ys=[]
            for y in range(600,882):
                pixels=[im.getpixel((x,y)) for x in range(144,192)]
                if sum(r<100 and g>170 and b>145 for r,g,b in pixels)>=2:
                    ys.append(y)
            assert ys
            tail=[y for y in ys if y>=max(ys)-46]
            y=(max(tail)+min(tail))//2-224
            assert 602<=y<=686,y
        else:
            y=764
        tap(524,y)
        menu=screen("slot-menu")
        rows,_=menu_rows(menu)
        assert len(rows)==8,rows
        tap(360,rows[2])
        screen("rendering")
        wait(lambda:'action=complete' in checklog(),210,'partial freeze')
        time.sleep(2)
        log=checklog()
        print(log,flush=True)
        assert 'action=render slots=8 ' in log and f'through={prefix}' in log and 'success=1 cancelled=0' in log
        frozen=screen('partial')
        assert flake(frozen,True)
        if prefix==6:
            # The first two live suffix buttons stay editable.
            tap(168,y+112)
            bypass=screen("after-suffix-bypass")
            def sw(im,a):
                return im.crop((148,a-18,187,a+19)).tobytes()
            assert sw(bypass,y+112)!=sw(frozen,y+112)
            assert flake(bypass,True)
            tap(168,y+112)
            restored=screen('after-suffix-restored')
            assert sw(restored,y+112)==sw(frozen,y+112)
            tap(168,y)
            assert sw(screen('prefix-locked'),y)==sw(frozen,y)
        panel()
    def thaw():
        panel()
        im=screen("after-play")
        snow=flake(im,True)
        assert snow
        tap(*snow)
        screen("thawed")
        log=checklog()
        print(log,flush=True)
        assert int(re.search(r'action=thaw replayed=(\d+)',log)[1])>48000*97
        panel()
    try:
        tap(90,384)
        if '--reverse' not in sys.argv: play('live')
        partial()
        play('cache')
        thaw()
        if '--reverse' in sys.argv: play('live')
        panel()
        screen('rack-after')
        shell("wm","user-rotation","lock","1")
        time.sleep(4)
        screen('landscape')
        events=adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I")
        assert APP not in events and shell('pidof',APP)==pid
    finally:
        checklog()
        (path/'device.log').write_text(adb('logcat','-d','-s','APEX_SEEK:I','APEX_PROFILE:I','AndroidRuntime:E','ActivityManager:E'))
        record(path,"memory.txt","dumpsys","meminfo",APP)
        screen('end')

def exercise_fx(path,pid):
    def tap(x,y):
        shell("input","tap",str(x),str(y))
        time.sleep(1.2)
    def screen(name):
        file=path/(name+'.png')
        screenshot(file)
        return Image.open(file).convert('RGB')
    def checklog():
        s=adb('logcat','-d','-s','APEX_FREEZE:I','APEX_PROFILE:I')
        (path/'freeze.log').write_text(s)
        return s
    def flake(im,active=False):
        # Locate the separate snowflake hit target by its face and stroke.
        # Work in real screenshot pixels, tolerating the status-bar offset.
        from collections import Counter
        import statistics
        ice=(114,232,255)
        def near(q,c):
            return abs(q[0]-c[0])<8 and abs(q[1]-c[1])<8 and abs(q[2]-c[2])<8
        points=[(x,y) for y in range(260,820,2) for x in range(245,700,2) if near(im.getpixel((x,y)),ice)]
        if not points:return None
        bins=Counter((x//20,y//20) for x,y in points)
        for (bx,by),k in bins.most_common(12):
            group=[(x,y) for x,y in points if abs(x-(bx*20+10))<=48 and abs(y-(by*20+10))<=44]
            if len(group)<10:continue
            x=round(statistics.median(pt[0] for pt in group))
            y=round(statistics.median(pt[1] for pt in group))
            borders=[im.getpixel((x+dx,y+dy)) for dx in (-27,27) for dy in range(-13,14,3)]
            if active and sum(near(q,ice) for q in borders)>10: return x,y
            if not active and sum(near(q,(19,35,56)) or near(q,(22,56,78)) for q in borders)>10:return x,y
        return None
    def panel():
        tap(358,1452)
        time.sleep(1)

    tap(90,384)
    panel()
    ready=screen("all-active")
    snow=flake(ready)
    assert snow
    # Two independent slot toggles, then reverse both. Verify the header
    # changed and the first and second switches agree with the header.
    def power(im, row):
        x, y = 168, 652+112*row
        p=[im.getpixel((a,b)) for a in range(x-24,x+25) for b in range(y-24,y+25)]
        red=sum(r>165 and g<150 and b<155 for r,g,b in p)
        green=sum(g>170 and b>145 and r<100 for r,g,b in p)
        assert max(red,green)>15,(red,green)
        return green>red
    before=ready.crop((76,490,275,580)).tobytes()
    assert all(power(ready,i) for i in (0,1))
    tap(168,652)
    one=screen("one-bypassed")
    assert not power(one,0) and power(one,1)
    tap(168,764)
    two=screen("two-bypassed")
    assert not any(power(two,i) for i in (0,1))
    assert len({before,one.crop((76,490,275,580)).tobytes(),two.crop((76,490,275,580)).tobytes()})==3
    tap(168,652)
    tap(168,764)
    restored=screen("all-restored")
    assert all(power(restored,i) for i in (0,1))
    tap(355,1365)
    time.sleep(3)
    first=screen("live")
    second=screen("live-again")
    assert before==restored.crop((76,490,275,580)).tobytes()
    assert restored.crop((288,525,480,578)).tobytes()!=first.crop((288,525,480,578)).tobytes()
    tap(460,1365)
    tap(255,1365)
    tap(*snow)
    wait(lambda:'action=complete' in checklog(),210,'freeze completion')
    assert f'action=render slots={WIDTH} ' in checklog() and 'success=1 cancelled=0' in checklog()
    time.sleep(2)
    locked=screen('frozen')
    assert flake(locked,True)
    tap(*snow)
    assert 'action=thaw' in checklog()
    screen("thawed")
    shell("wm","user-rotation","lock","1")
    time.sleep(4)
    screen("landscape")
    assert shell('pidof',APP)==pid
    print("PASS FX bypass, counters, real-time output, freeze and thaw",flush=True)


if __name__=="__main__":
    assert os.getenv("GITHUB_ACTIONS")=="true" and shell('getprop','ro.kernel.qemu')=='1'
    assert "package:"+APP not in shell("pm","list","packages").splitlines()
    OUT.mkdir()
    package("all")
    shell("settings","put","secure","immersive_mode_confirmations","confirmed")
    shell("wm","fixed-to-user-rotation","enabled")
    shell("wm","size","720x1500")
    shell("wm","density","320")
    shell("input","keyevent","KEYCODE_WAKEUP")
    shell("wm","dismiss-keyguard")
    record(OUT,"memory.txt","cat","/proc/meminfo")
    record(OUT,"cpu.txt","cat","/sys/devices/system/cpu/online")
    # The launcher may be ready before shared storage has been mounted.
    def stage():
        try:
            shell("mkdir","-p","/sdcard/Download")
            adb("push",TEST,"/sdcard/Download/"+TEST)
            return int(shell("stat","-c","%s","/sdcard/Download/"+TEST))==Path(TEST).stat().st_size
        except (ValueError,subprocess.CalledProcessError,subprocess.TimeoutExpired):
            time.sleep(3)
            return False
    wait(stage,90,"shared Download folder")
    shell("am","broadcast","-a","android.intent.action.MEDIA_SCANNER_SCAN_FILE","-d","file:///sdcard/Download/"+TEST)
    shell("settings","put","system","screen_off_timeout","600000")
    time.sleep(14)
    run(1,"all")
