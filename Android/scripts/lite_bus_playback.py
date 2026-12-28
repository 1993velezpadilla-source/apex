"""Compare Lite previews using generated test tones on a disposable Android emulator."""
import io
from PIL import Image
import sys
import array
import math
import hashlib
import os
import re
from pathlib import Path
import struct
import subprocess
import time
import wave
import xml.etree.ElementTree as ET
import zipfile

from test_project_cold_open import adb, nodes, tap_node, projectlog, screenshot, wait

APP = 'com.xziel.apex.lite'
OUT = Path("results")
RATE = 48000
TEST = "LiteBench.apexzip"
node = ET.SubElement
WARM = sys.argv[1].startswith("warm")
CASE = sys.argv[1].removeprefix("warm")
SEQUENCES = {'normal': ['old', 'new'], 'reverse': ['new', 'old'], 'stress': ['oldall', 'all'], 'stressreverse': ['all', 'oldall'], 'perf': ['oldallboost', 'allboost'], 'perfreverse': ['allboost', 'oldallboost']}
SEQUENCES.update({'vocal':['oldvocal','vocal'],'vocalreverse':['vocal','oldvocal']})
SEQUENCES.update({'offon':['all','allboost'],'onoff':['allboost','all'],
                  'oldoffon':['oldall','oldallboost'],'oldonoff':['oldallboost','oldall']})
SEQUENCES['scope']=['oldvocal','vocal']
assert CASE in SEQUENCES
# Generated curve with seven active bands plus HPF and a bell. It comes
# from test controls on a newly created instance, never a saved user file.
SYNTHETIC_G10 = "ZzEwc3RhdGUAASF2ZXJzaW9uAAEFAQMAAABnMTAuaW5wdXQAAQkEAAAAAAAA4D9nMTAuYmFuZDMxAAEJBAAAAEDherQ/ZzEwLmJhbmQ2MwABCQQAAAAA16PgP2cxMC5iYW5kMTI1AAEJBAAAACCF6+E/ZzEwLmJhbmQyNTAAAQkEAAAAAAAA4D9nMTAuYmFuZDUwMAABCQQAAAAAAADgP2cxMC5iYW5kMWsAAQkEAAAAAAAA4D9nMTAuYmFuZDJrAAEJBAAAAGC4HuU/ZzEwLmJhbmQ0awABCQQAAACgcD3qP2cxMC5iYW5kOGsAAQkEAAAAIK5H6T9nMTAuYmFuZDE2awABCQQAAADgehTuP2cxMC5vdXRwdXQAAQkEAAAAwMzM5D9nMTAuYW5hbG9nAAEJBAAAAAAAAAAAZzEwLnF1YWxpdHkAAQkEAAAAAAAAAABnMTAuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmhwZgABCQQAAADA9SjMP2cxMC5scGYAAQkEAAAAAAAA8D9nMTAuYmVsbDEuZW5hYmxlZAABCQQAAAAAAADwP2cxMC5iZWxsMS5mcmVxAAEJBAAAAADXo+g/ZzEwLmJlbGwxLmdhaW4AAQkEAAAAoHA96j9nMTAuYmVsbDEucQABCQQAAACA61HYP2cxMC5iZWxsMi5lbmFibGVkAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmZyZXEAAQkEAAAAAAAA4D9nMTAuYmVsbDIuZ2FpbgABCQQAAAAAAADgP2cxMC5iZWxsMi5xAAEJBAAAAMCMmNg/ZzEwLmJlbGwzLmVuYWJsZWQAAQkEAAAAAAAAAABnMTAuYmVsbDMuZnJlcQABCQQAAAAAAADgP2cxMC5iZWxsMy5nYWluAAEJBAAAAAAAAOA/ZzEwLmJlbGwzLnEAAQkEAAAAwIyY2D9nMTAuYmVsbDEuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmJ5cGFzcwABCQQAAAAAAAAAAGcxMC5iZWxsMy5ieXBhc3MAAQkEAAAAAAAAAAAA"



def package(variant):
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
            if 'vocal' in variant:
                # Smooth 7 kHz bursts at 1 Hz to exercise the detector after the bus stack.
                v += int((10500 if CASE=="scope" else 2350) * math.sin(2 * math.pi * 7000 * t) * math.sin(math.pi * t)**18)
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
    if 'vocal' in variant:
        bus.append(('De-Esser','DeEsser',0x41584453))
    if 'all' in variant:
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
    if CASE=="scope":
        # Put the tested vocal bus at the top. For this visual probe only
        # isolate De-Esser from other inserts, using the same burst timing.
        bus=[('De-Esser','DeEsser',0x41584453)]
    def identity(t):
        return (20-t) if CASE=="scope" and t in (1,19) else t
    for i in range(1,20):
        t=identity(i)
        ident = 'TRK_'+str(identity(t))
        title = 'Bus' if t == 19 else 'Source '+str(t)
        node(tracks,"Track", id=ident, name=title, role='2' if t==19 else '0', index=str(identity(t)-1), volume='0.6', pan='0', hasPlugins='1')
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
        node(clips,"AudioClip",id='CLP_'+str(i+1),trackID='TRK_'+str(identity(track)),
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
    apk,=Path('old' if folder.startswith('old') else 'new').rglob("*.apk")
    (path/"package.txt").write_text(apk.name)
    (path/"digest.txt").write_text(hashlib.sha256(apk.read_bytes()).hexdigest())
    (path/"revision.txt").write_text("52320200100" if folder.startswith("old") else "52331628985")
    package(folder)
    (path/"test-hash.txt").write_text(hashlib.sha256(zipfile.ZipFile(TEST).read("project.dawproj")).hexdigest())
    adb("push",TEST,"/sdcard/Download/"+TEST)
    shell("am","broadcast","-a","android.intent.action.MEDIA_SCANNER_SCAN_FILE","-d","file:///sdcard/Download/"+TEST)
    aapt=Path(os.environ["ANDROID_HOME"])/"build-tools/35.0.0/aapt"
    info=subprocess.check_output([aapt,"dump","badging",apk],text=True)
    assert "package: name='"+APP+"'" in info and "native-code: 'x86_64'" in info
    if turn>1:
        assert 'Success' in adb('uninstall',APP)
    assert 'Success' in adb('install','--no-incremental','-g',str(apk))
    shell("wm","user-rotation","lock","0")
    adb("logcat","-c")
    shell("am","start","-W","-n",APP+"/.ApexImmersiveActivity")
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
    def tap(x,y):
        shell("input","tap",str(x),str(y))
        time.sleep(1.2)
    def label_mid(file,x0,x1,y0,y1):
        import statistics
        im=Image.open(file).convert('RGB')
        yy=[y for y in range(y0,y1) for x in range(x0,x1)
            if (rgb:=im.getpixel((x,y)))[0]>200 and rgb[1]<90 and rgb[2]>80]
        assert len(yy)>230, (file,len(yy))
        return round(statistics.median(yy))
    def graphics(tag):
        for attempt in range(3):
            top=path/("top-"+tag+".png")
            screenshot(top)
            tap(610,label_mid(top,15,98,0,180))
            settings=path/("settings-"+tag+".png")
            screenshot(settings)
            im=Image.open(settings).convert('RGB')
            if sum(im.getpixel((x,y))[0]>190 for x in range(15,98) for y in range(20,145))<90:break
        tap(331,label_mid(settings,65,198,400,655)+205)
        sheet=path/("graphics-"+tag+".png")
        screenshot(sheet)
        mid=label_mid(sheet,65,198,400,655)
        if tag=="closed":
            tap(605,mid+16)
        else:
            tap(348,mid+492)
    if CASE=="scope":
        tap(355,1365)
        tap(360,1444)
        screenshot(path/"rack.png")
        rack=Image.open(path/"rack.png").convert("RGB")
        pts=[(x,y) for y in range(340,1180) for x in range(92,222)
             if (pix:=rack.getpixel((x,y)))[0]<46 and pix[1]>200 and 162<pix[2]<230]
        if len(pts)>75:
            import statistics
            x,y=(int(statistics.median(col)) for col in zip(*pts))
            tap(x+112,y)
        else:
            tap(280,644)
        for delay,tag in [(1.5,"early"),(7.0,"filled"),(1.42,"moving")]:
            time.sleep(delay)
            screenshot(path/("editor-"+tag+".png"))
        events=adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I")
        assert APP not in events and shell("pidof",APP),events
        record(path,"ram.txt","dumpsys","meminfo",APP)
        shell("am","force-stop",APP)
        return
    start_menu=time.monotonic()
    boosted='boost' in folder
    if boosted:
        graphics("off")
        log=adb("logcat","-d","-s","APEX_BOOST:I")
        print(log,flush=True)
        assert "enabled=1 quality=4 decorHz=10" in log
    else:
        graphics("closed")
        log=adb("logcat","-d","-s","APEX_BOOST:I")
        assert "enabled=1" not in log
    (path/"start-state.log").write_text(log)
    time.sleep(max(0,14-(time.monotonic()-start_menu)))
    screenshot(path/"pre-play.png")
    (path/"menu-duration.txt").write_text(str(time.monotonic()-start_menu))
    record(path,"audio-ready.txt","dumpsys","media.audio_flinger")
    t0=time.monotonic()
    shell("input","tap","355","1365")
    times=[]
    for seconds in ((3,30,60,70) if WARM and turn == 1 else (3,30,60,81,90,100)):
        time.sleep(max(0, seconds-(time.monotonic()-t0)))
        record(path,"audio-"+str(seconds)+".txt","dumpsys","media.audio_flinger")
        times.append(round(time.monotonic()-t0,3))
        print("elapsed", times[-1], flush=True)
    (path/"times.txt").write_text(str(times))
    screenshot(path/"after.png")
    log=adb("logcat","-d","-s","APEX_QUEUE:I","APEX_BOOST:I","APEX_PROJECT_OPEN:I")
    (path/"stats.log").write_text(log)
    record(path,"ram.txt","dumpsys","meminfo",APP)
    if boosted:
        graphics("on")
        log=adb("logcat","-d","-s","APEX_BOOST:I")
        print(log,flush=True)
        (path/"boost.log").write_text(log)
        assert "enabled=0 quality=4" in log and "enabled=0 quality=4 decorHz=10" not in log
    events=adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I")
    assert APP not in events and shell("pidof",APP),events
    # Capture only the synthetic test instance's slot decisions.
    if shell("id","-u")=="0":
        audit="/data/user/0/"+APP+"/DAW_Core/plugin_ui_flow.log"
        try:
            lines=shell("cat",audit).splitlines()
            lines=[line for line in lines if "PluginChainCore::" in line or "restorePluginChainsState" in line]
            (path/"slots.log").write_text("\n".join(lines))
        except (subprocess.CalledProcessError,subprocess.TimeoutExpired):
            print("No optional plugin audit on this image.",flush=True)
    shell("am","force-stop",APP)

if __name__=="__main__":
    assert os.getenv("GITHUB_ACTIONS")=="true" and shell('getprop','ro.kernel.qemu')=='1'
    assert "package:"+APP not in shell("pm","list","packages").splitlines()
    OUT.mkdir()
    # Disposable, empty, debuggable CI emulator only. Use the Android
    # debug bridge's test mode to read our own plugin audit after scoring.
    # No APK modification or dependency on this mode for normal playback.
    if shell("getprop","ro.debuggable") == "1":
        print(adb("root"),flush=True)
        time.sleep(4)
        adb("wait-for-device")
        assert shell('getprop','ro.kernel.qemu')=='1'
    (OUT/"audit-available.txt").write_text(str(shell("id","-u")=="0"))
    package("new")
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
    time.sleep(42)
    # Use both orderings to account for cold-boot services.
    sequence=SEQUENCES[CASE]
    if WARM:
        run(1,"all" if CASE in ("offon","onoff") else "oldall")
        time.sleep(4)
    for turn,variant in enumerate(sequence,2 if WARM else 1):
        print('trial',turn,variant,flush=True)
        run(turn,variant)
        time.sleep(4)
