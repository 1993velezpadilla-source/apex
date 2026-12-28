"""Compare Lite previews using generated test tones on a disposable Android emulator."""
import io
from PIL import Image
import sys
import array
import math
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
CASE = sys.argv[1]
assert CASE in ('four','ten','bypass','extra')
LAYERS = 10 if CASE == 'ten' else 4
# Generated curve with seven active bands plus HPF and a bell. It comes
# from test controls on a newly created instance, never a saved user file.
SYNTHETIC_G10 = "ZzEwc3RhdGUAASF2ZXJzaW9uAAEFAQMAAABnMTAuaW5wdXQAAQkEAAAAAAAA4D9nMTAuYmFuZDMxAAEJBAAAAEDherQ/ZzEwLmJhbmQ2MwABCQQAAAAA16PgP2cxMC5iYW5kMTI1AAEJBAAAACCF6+E/ZzEwLmJhbmQyNTAAAQkEAAAAAAAA4D9nMTAuYmFuZDUwMAABCQQAAAAAAADgP2cxMC5iYW5kMWsAAQkEAAAAAAAA4D9nMTAuYmFuZDJrAAEJBAAAAGC4HuU/ZzEwLmJhbmQ0awABCQQAAACgcD3qP2cxMC5iYW5kOGsAAQkEAAAAIK5H6T9nMTAuYmFuZDE2awABCQQAAADgehTuP2cxMC5vdXRwdXQAAQkEAAAAwMzM5D9nMTAuYW5hbG9nAAEJBAAAAAAAAAAAZzEwLnF1YWxpdHkAAQkEAAAAAAAAAABnMTAuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmhwZgABCQQAAADA9SjMP2cxMC5scGYAAQkEAAAAAAAA8D9nMTAuYmVsbDEuZW5hYmxlZAABCQQAAAAAAADwP2cxMC5iZWxsMS5mcmVxAAEJBAAAAADXo+g/ZzEwLmJlbGwxLmdhaW4AAQkEAAAAoHA96j9nMTAuYmVsbDEucQABCQQAAACA61HYP2cxMC5iZWxsMi5lbmFibGVkAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmZyZXEAAQkEAAAAAAAA4D9nMTAuYmVsbDIuZ2FpbgABCQQAAAAAAADgP2cxMC5iZWxsMi5xAAEJBAAAAMCMmNg/ZzEwLmJlbGwzLmVuYWJsZWQAAQkEAAAAAAAAAABnMTAuYmVsbDMuZnJlcQABCQQAAAAAAADgP2cxMC5iZWxsMy5nYWluAAEJBAAAAAAAAOA/ZzEwLmJlbGwzLnEAAQkEAAAAwIyY2D9nMTAuYmVsbDEuYnlwYXNzAAEJBAAAAAAAAAAAZzEwLmJlbGwyLmJ5cGFzcwABCQQAAAAAAAAAAGcxMC5iZWxsMy5ieXBhc3MAAQkEAAAAAAAAAAAA"
assert LAYERS in (4, 10)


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
    if variant=='extra':
        bus.append(bus[2])
    for t in range(1,20):
        ident = 'TRK_'+str(t)
        title = 'Bus' if t == 19 else 'Source '+str(t)
        node(tracks,"Track", id=ident, name=title, role='2' if t==19 else '0', index=str(t-1), volume='0.6', pan='0', hasPlugins='1')
        route('RN_'+str(t), title, '1' if t==19 else '0', ident, 'master' if t in (1,19) else 'RN_19')
        chain = node(node(chains,"TrackPlugins",trackId=ident),"PluginChain",chainOutputMixNormalized="1.0")
        for i,(name,plugin,uid) in enumerate(bus if t == 19 else voice):
            count = '2' if t==19 else '1'
            slot = node(chain, 'Slot', index=str(i), bypassed=str(int(t<=2 or (variant=='bypass' and plugin=='G10'))), slotMixNormalized='1.0',slotMixBypass='0',executionMode='in_process')
            node(slot,'Description',identitySchemaVersion='2',name='APEX '+name,descriptiveName='APEX '+name,
                 pluginFormatName='APEX Native',manufacturerName='APEX',fileOrIdentifier='APEX::'+plugin,
                 uniqueId=str(uid),deprecatedUid=str(uid),isInstrument='0',numInputChannels=count,numOutputChannels=count)
            node(slot, 'Layout',mainInputChannels=count,mainOutputChannels=count)
            if plugin=='G10':
                node(slot,'State',data=SYNTHETIC_G10)
    node(node(tracks,"MasterTrack"),"Track",id="master",name="Master")
    # Keep exactly LAYERS active tuners plus a reference track. The
    # first four layers switch clips as the test runs, with distinct
    # source offsets for the simultaneous tracks.
    parts = [(1, 0, 40, 0)]
    for lane in range(LAYERS):
        cut = (6 + 3 * lane) if lane < 4 else 30
        parts.append((lane + 3, 0, cut, lane + 1))
        if cut < 30:
            parts.append((lane + 3, cut, 30 - cut, lane + 1 + cut))
    while len(parts) < 21:
        parts.append((len(parts) - 5, 31, 4, 4))
    assert len(parts) == 21
    for i, (track,start,length,offset) in enumerate(parts):
        node(clips,"AudioClip",id='CLP_'+str(i+1),trackID='TRK_'+str(track),
             name="Test "+str(i+1), sourceFile=src, type="0", startPosition=str(start*RATE),
             sourceOffset=str(offset*RATE),length=str(length*RATE),muted=str(int(i>=19)))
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
            assert tap_node(row,"Wait") or tap_node(row,"Close app")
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
                shell("input","tap","202","860")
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
    apk,=Path('old' if folder=='old' else 'new').rglob("*.apk")
    package(folder)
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
        assert re.search(r"restore=ready tracks=19 clips=21 decoded=[1-9]",projectlog()),projectlog()
    finally:
        print(projectlog(),flush=True)
        (path/"restore.log").write_text(projectlog())
        screenshot(path/"opened.png")
    time.sleep(4)
    screenshot(path/"ready.png")
    record(path,"audio-ready.txt","dumpsys","media.audio_flinger")
    t0=time.monotonic()
    shell("input","tap","355","1365")
    time.sleep(2)
    screenshot(path/"before.png")
    record(path,"audio-start.txt","dumpsys","media.audio_flinger")
    t1=time.monotonic()
    time.sleep(6)
    record(path,"audio-still.txt","dumpsys","media.audio_flinger")
    shell("dumpsys","gfxinfo",APP,"reset")
    t=time.monotonic()
    for i in range(4):
        y1,y2=('1080','410') if i<2 else ('410','1080')
        shell('input','swipe','562',y1,'562',y2,'680')
        time.sleep(1.6)
    elapsed=time.monotonic()-t
    info=record(path,"gfx.txt","dumpsys","gfxinfo",APP,"framestats")
    record(path,"audio.txt","dumpsys","media.audio_flinger")
    times=[round(t1-t0,3), round(t-t1,3), round(time.monotonic()-t,3)]
    print("tap to start, steady, swipes (seconds)",times,flush=True)
    (path/"times.txt").write_text(" ".join(str(x) for x in times))
    (path/"queue.txt").write_text(adb("logcat","-d","-s","APEX_QUEUE:I","APEX_AUDIO_STATS:I"))
    mem=record(path,"ram.txt","dumpsys","meminfo",APP)
    screenshot(path/"after.png")
    # Stop, return to start, and measure a new Play without taking a
    # screenshot during the first two seconds after the button press.
    shell("input","tap","471","1365")
    time.sleep(1.2)
    shell("input","tap","250","1365")
    time.sleep(1.4)
    screenshot(path/"stopped.png")
    record(path,"audio-stop.txt","dumpsys","media.audio_flinger")
    shell("input","tap","355","1365")
    time.sleep(2)
    record(path,"audio-replay.txt","dumpsys","media.audio_flinger")
    screenshot(path/"replayed.png")
    print(turn,folder,round(elapsed,2),[s.strip() for s in info.splitlines() if 'percentile' in s or 'Janky frames' in s or 'Total frames rendered' in s][:7],
          [s.strip() for s in mem.splitlines() if 'TOTAL PSS' in s],flush=True)
    shell("wm","user-rotation","lock","1")
    time.sleep(3)
    screenshot(path/"landscape.png")
    events=adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I")
    assert APP not in events and shell("pidof",APP),events
    shell("am","force-stop",APP)


if __name__=="__main__":
    assert os.getenv("GITHUB_ACTIONS")=="true" and shell('getprop','ro.kernel.qemu')=='1'
    assert "package:"+APP not in shell("pm","list","packages").splitlines()
    OUT.mkdir()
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
    order = ("new", "old", "old", "new") if LAYERS == 4 else ("old", "new", "new", "old")
    if CASE == 'bypass':
        order=('bypass','new','new','bypass')
    elif CASE == 'extra':
        order=('new','extra','extra','new')
    time.sleep(12)
    order=(order[1],order[0],order[3],order[2])
    for turn,folder in enumerate(order,1):
        run(turn,folder)
