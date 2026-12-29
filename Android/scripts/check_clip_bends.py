"""Check the clip midpoint drags, guide visibility and restoration using generated test tones on a disposable Android emulator."""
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
TEST = "FadeTest.apexzip"
node = ET.SubElement


def package():
    # Two 1-second linear ramps in a 2.4-second clip. A synthetic carrier
    # makes the envelope visible in the source peaks even when F is off.
    buf = io.BytesIO()
    wave_data=array.array('h')
    for i in range(3*RATE):
        s=int(19600*math.sin(2.0*math.pi*440*i/RATE)*(0.88+0.12*math.sin(i/2400)))
        wave_data.extend((s,s))
    with wave.open(buf,"wb") as w:
        w.setparams((2,2,RATE,0,'NONE','not compressed'))
        w.writeframes(wave_data.tobytes())
    audio = buf.getvalue()
    checksum = 14695981039346656037
    for b in audio:
        checksum = ((checksum ^ b) * 1099511628211) & 0xffffffffffffffff
    src = "Media/0/calibration.wav"
    manifest = ET.Element("APEXPackage", version="1")
    node(manifest, "Asset", path=src, size=str(len(audio)), checksum=f"{checksum:x}")
    doc = ET.Element("DAWProject", version="10", name="FadeTest", projectSampleRate="48000")
    tracks, clips = node(doc, "Tracks"), node(doc, "Clips")
    graph = node(doc, "RoutingGraph")
    nodes, connections = node(graph, "Nodes"), node(graph, "Connections")

    ident='TRK_1'
    node(tracks,"Track", id=ident, name="Lead vocal", role="0", index="0",
         volume="0.6", pan="0", hasPlugins="0")
    node(node(tracks,"MasterTrack"),"Track",id="master",name="Master")
    node(nodes, 'RoutingNode', id="master", name="Master", type="3", trackId="master", channelCount="2", active="1")
    node(nodes, 'RoutingNode', id="RN_1", name="Lead vocal", type="0", trackId=ident, channelCount="2", active="1")
    node(connections, 'Connection', id="RC_1", source="RN_1", dest="master", type="0", gain="1.0", active="1", bypassed="0")
    node(clips,"AudioClip",id="CLP_1",trackID=ident, name="Fade test", sourceFile=src,
         type="0",startPosition="0",sourceOffset="0",length=str(12*RATE//5),muted="0",
         fadeInLength=str(RATE),fadeOutLength=str(RATE),fadeInCurve="0",fadeOutCurve="0")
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
        assert re.search(r"restore=ready tracks=1 clips=1 decoded=[1-9]",projectlog()),projectlog()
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

    exercise(path,pid)


def exercise(path,pid):
    import statistics
    stats={}
    def snap(name):
        time.sleep(1.25)
        screenshot(path/(name+".png"))
        p=Image.open(path/(name+".png")).convert("RGB")
        def grip(x):
            pts=[(i,j) for i in range(x-28,x+28) for j in range(393,502)
                 if max(abs(a-b) for a,b in zip((88,225,241),p.getpixel((i,j)))) < 15]
            if len(pts)<35: return None
            return [round(statistics.median(a) ) for a in zip(*pts)]
        white=sum(1 for x in range(244,667) for y in range(396,497)
                  if min(p.getpixel((x,y)))>200 and max(p.getpixel((x,y)))-min(p.getpixel((x,y)))<38)
        grips=[grip(316),grip(596)]
        stats[name]=dict(grips=grips,white=white)
        print(name,stats[name],flush=True)
        (path/"measure.json").write_text(json.dumps(stats,indent=2))
        return grips,p.crop((248,396,665,497))
    def toggle():
        shell("input","tap","421","368")
    def drag(pt,dy):
        shell('input','swipe',str(pt[0]),str(pt[1]),str(pt[0]),str(pt[1]+dy),'500')
    try:
        start,_=snap('initial')
        toggle()
        linear,_=snap('on')
        assert all(linear) and all(abs(y-446)<10 for x,y in linear),linear
        drag(linear[0],-137)
        first,_=snap('bend-in')
        drag(first[1],137)
        both,opened=snap('both')
        toggle()
        hidden,body=snap('off')
        toggle()
        restored,again=snap('restored')
        drag(restored[0],210)
        second,_=snap('reverse-in')
        drag(second[1],-210)
        rev,_=snap('reverse-both')
        toggle()
        off2,_=snap('off-again')
        assert start==hidden==off2==[None,None]
        # The limits of the old quadratic were near y=419 and y=474.
        assert both[0][1]<413 and both[1][1]>480,both
        assert rev[1][1]<413 and rev[0][1]>480,rev
        assert both==restored
        assert stats["both"]["white"]>150 and stats["restored"]["white"]>150
        assert all(stats[k]["white"]<50 for k in ["initial","off","off-again"])
        assert body.tobytes()!=opened.tobytes()
        diff=sum(a!=b for a,b in zip(again.getdata(),opened.getdata()))
        print("restored different pixels",diff)
        assert diff<140
        assert shell("pidof",APP)==pid
        print("PASS: both bends on Android, hide and restore",flush=True)
    finally:
        screenshot(path/"end.png")
        (path/"profile.log").write_text(adb("logcat","-d","-s","APEX_PROFILE:I","AndroidRuntime:E"))

if __name__=="__main__":
    assert os.getenv("GITHUB_ACTIONS")=="true" and shell('getprop','ro.kernel.qemu')=='1'
    assert "package:"+APP not in shell("pm","list","packages").splitlines()
    OUT.mkdir()
    package()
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
    run(1,"fade")
