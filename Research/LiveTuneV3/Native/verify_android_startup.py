"""Actual emulator startup; retain full launch/crash evidence even if process dies."""
import pathlib, subprocess, sys, time, io, re
from PIL import Image
import xml.etree.ElementTree as ET
package = "com.xziel.apex.livetunev3research.r2"
out = pathlib.Path("v3-startup-evidence")
out.mkdir(exist_ok=True)
def adb(*args, check=True):
    return subprocess.run(["adb", *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=check, timeout=90).stdout
# The emulator runner can report boot complete before device-profile overlays
# finish applying. A UI-mode change during first launch recreates JuceActivity
# and JUCE can exit the process cleanly. Settle the device before cold launch;
# keep all existing foreground, PID and screenshot gates strict.
adb("shell", "cmd", "activity", "wait-for-broadcast-idle")
adb("install", "-r", sys.argv[1])
adb("shell", "cmd", "activity", "wait-for-broadcast-idle")
pre_auto=adb("shell","settings","get","system","accelerometer_rotation").decode().strip()
pre_rotation=adb("shell","settings","get","system","user_rotation").decode().strip()
adb("shell", "settings", "put", "system", "accelerometer_rotation", "0")
adb("shell", "settings", "put", "system", "user_rotation", "0")
adb("shell", "cmd", "activity", "wait-for-broadcast-idle")
time.sleep(5)
adb("shell", "am", "force-stop", package)
adb("logcat", "-b", "all", "-c")
with (out/"launch-live.log").open("wb") as stream:
    capture = subprocess.Popen(["adb","logcat","-b","all","-v","threadtime"],stdout=stream,stderr=subprocess.STDOUT)
    try:
        component = adb("shell", "cmd", "package", "resolve-activity", "--brief", package).decode().strip().splitlines()[-1]
        assert component.startswith(package + "/"), component
        launch=adb("shell", "am", "start", "-W", "-n", component,check=False)
        (out/"launch.txt").write_bytes(launch)
        print(launch.decode(errors="replace"),flush=True)
        assert re.search(r"(?m)^Status:\s*ok\s*$", launch.decode(errors="replace")), "Activity launch not confirmed"
        initial_pid = None
        for index in range(2):
            time.sleep(8)
            focus=adb("shell","dumpsys","activity","activities").decode(errors="replace")
            (out / f"foreground-{index}.txt").write_text(focus, encoding="utf-8")
            resumed=[line for line in focus.splitlines() if re.search(r"\b(?:mResumedActivity|topResumedActivity|ResumedActivity)\b",line)]
            assert any(re.search(r"(?<![\w.])" + re.escape(package) + r"/",line) for line in resumed), "APEX activity is not resumed"
            raw = adb("exec-out", "screencap", "-p")
            (out / f"startup-{index}.png").write_bytes(raw)
            pid=adb("shell","pidof",package,check=False).decode().strip()
            assert pid and all(p.isdigit() for p in pid.split()), "App process not alive"
            if initial_pid is None:
                initial_pid = pid.split()[0]
            assert initial_pid in pid.split(), "APEX restarted between startup samples"
            im=Image.open(io.BytesIO(raw)).convert("RGB")
            w,h=im.size
            panel=im.crop((w//10,h//5,w*9//10,h*4//5))
            pixels=list(panel.getdata())
            histogram=panel.convert("L").histogram()
            bright_fraction=sum(histogram[48:])/len(pixels)
            assert bright_fraction > 0.002, "Dark but empty startup panel: no visible controls detected"
            dark=sum(1 for r,g,b in pixels if abs(r-5)<=12 and abs(g-11)<=12 and abs(b-19)<=12)
            print("startup",index,"pid",pid,"background_fraction",dark/len(pixels),"bright_fraction",bright_fraction,flush=True)
            assert dark/len(pixels)>.25,"Expected painted APEX panel, not blank startup"
        print("Android startup screen PASS (emulator only)")

        # The editor now opens muted. Exercise settings and return via accessibility.
        def tap_named(target):
            adb("shell","uiautomator","dump","/sdcard/v3-window.xml")
            xml=adb("shell","cat","/sdcard/v3-window.xml")
            (out/"tune-window.xml").write_bytes(xml)
            nodes=ET.fromstring(xml).iter("node")
            for node in nodes:
                names=[node.get("text","").strip().lower(),node.get("content-desc","").strip().lower()]
                if not any(target in name for name in names) and not (target=="audio settings" and "⚙" in names) and not (target=="back to live tune" and "back" in names):
                    continue
                coords=[int(v) for v in re.findall(r"\d+",node.get("bounds",""))]
                if len(coords)==4 and coords[2]>coords[0] and coords[3]>coords[1]:
                    adb("shell","input","tap",str((coords[0]+coords[2])//2),str((coords[1]+coords[3])//2))
                    return
            raise AssertionError("Accessible control not found: "+target)

        def capture_editor(name,landscape):
            for attempt in range(10):
                time.sleep(1)
                raw=adb("exec-out","screencap","-p")
                im=Image.open(io.BytesIO(raw)).convert("RGB")
                w,h=im.size
                if (w>h)==landscape:
                    break
            else:
                raise AssertionError("Requested editor orientation not reached: "+name)
            (out/(name+".png")).write_bytes(raw)
            # Require the three actual APEX accent families, not just dark pixels.
            # These broad thresholds tolerate emulator rasterization; they are not
            # a substitute for visually reviewing text, spacing and hit targets.
            px=list(im.crop((w//20,h//12,w*19//20,h*11//12)).getdata())
            pink=sum(r>150 and g<110 and b>65 and r>b for r,g,b in px)
            cyan=sum(r<100 and g>125 and b>165 for r,g,b in px)
            violet=sum(r>70 and g<125 and b>150 and b>r+40 for r,g,b in px)
            print("Editor",name,"size",w,h,"accents",pink,cyan,violet,flush=True)
            assert min(pink,cyan,violet)>5,"Missing native APEX editor accents"
            assert initial_pid in adb("shell","pidof",package).decode().split(),"Editor process restarted"

        # Exercise the production custom popup through actual Android taps.
        # No microphone permission or audio device is used by this test.
        def menu_nodes(name):
            adb("shell","uiautomator","dump","/sdcard/v3-menu.xml")
            xml=adb("shell","cat","/sdcard/v3-menu.xml")
            (out/(name+".xml")).write_bytes(xml)
            return list(ET.fromstring(xml).iter("node"))
        def node_label(n):
            return (n.get("text","")+" "+n.get("content-desc","")).strip().lower()
        def node_bounds(n):
            return tuple(int(v) for v in re.findall(r"\d+",n.get("bounds","")))
        def tap_node(n):
            x1,y1,x2,y2=node_bounds(n)
            assert x2>x1 and y2>y1
            adb("shell","input","tap",str((x1+x2)//2),str((y1+y2)//2))
        def exercise_menus(orientation):
            specs=[
                ("range","vocal range",["Full","Baritone / Bass","Alto / Tenor","Soprano"]),
                ("key","key",["C / B#","C# / Db","D","D# / Eb","E / Fb","F / E#","F# / Gb","G","G# / Ab","A","A# / Bb","B / Cb"]),
                ("scale","scale",["Chromatic","Major","Minor"])
            ]
            def spinner(nodes,title):
                return next(n for n in nodes if n.get("class")=="android.widget.Spinner" and title in node_label(n))
            for name,title,items in specs:
                prefix="menu-"+name+"-"+orientation
                tap_node(spinner(menu_nodes(prefix+"-closed"),title))
                time.sleep(.5)
                nodes=menu_nodes(prefix+"-open")
                rows=[]
                for item in items:
                    matches=[n for n in nodes if n.get("class")=="android.widget.Button" and "choose "+item.lower() in node_label(n)]
                    # Require exact option identity; a bare D cannot match D#.
                    matches=[n for n in matches if any(v.strip().lower()=="choose "+item.lower()
                        for v in (n.get("text",""),n.get("content-desc","")))]
                    assert len(matches)==1,(prefix,item,"option absent or ambiguous")
                    rows.append(matches[0])
                raw=adb("exec-out","screencap","-p")
                (out/(prefix+".png")).write_bytes(raw)
                width,height=Image.open(io.BytesIO(raw)).size
                boxes=[node_bounds(n) for n in rows]
                for i,(x1,y1,x2,y2) in enumerate(boxes):
                    assert 0<=x1<x2<=width and 0<=y1<y2<=height,(prefix,"clipped",boxes[i])
                    # Accessibility bounds round outward at fractional Android
                    # display scales: adjacent native rows can share 1 physical
                    # pixel (observed at y=1249/1250). Any larger overlap fails.
                    assert all(min(x2,b)-max(x1,a)<=1 or min(y2,d)-max(y1,c)<=1
                        for a,c,b,d in boxes[:i]),(prefix,"overlap",boxes[i])
                tap_node(rows[-1])
                time.sleep(.5)
                closed=menu_nodes(prefix+"-selected")
                assert items[-1].lower() in node_label(spinner(closed,title)),(prefix,"selection not applied")
                assert not any("choose "+items[-1].lower() in node_label(n) for n in closed),(prefix,"menu did not close")
                tap_node(spinner(closed,title))
                time.sleep(.5)
                reopened=menu_nodes(prefix+"-reopened")
                first=next(n for n in reopened if n.get("class")=="android.widget.Button" and any(
                    v.strip().lower()=="choose "+items[0].lower() for v in (n.get("text",""),n.get("content-desc",""))))
                tap_node(first)
                time.sleep(.4)
                assert items[0].lower() in node_label(spinner(menu_nodes(prefix+"-restored"),title))
                print(prefix,len(items),"visible, selection, close and reopen PASS",flush=True)

        old_auto=pre_auto
        old_rotation=pre_rotation
        try:
            adb("shell","settings","put","system","accelerometer_rotation","0")
            adb("shell","settings","put","system","user_rotation","0")
            time.sleep(2)
            # Bypass must never navigate to settings or open a device.
            # On cold startup the power icon is visible but inactive.
            tap_named("enable pitch correction")
            time.sleep(1)
            tap_named("audio settings")
            time.sleep(1)
            tap_named("back to live tune")
            capture_editor("editor-portrait",False)
            exercise_menus("portrait")
            # Capture the real A4 settings card through accessibility, without
            # enabling audio or changing the reference frequency.
            def tap_calibration(opening):
                adb("shell","uiautomator","dump","/sdcard/v3-calibration.xml")
                xml=adb("shell","cat","/sdcard/v3-calibration.xml")
                (out/("calibration-before.xml" if opening else "calibration-open.xml")).write_bytes(xml)
                nodes=list(ET.fromstring(xml).iter("node"))
                if not opening:
                    assert any("reset 440 hz" in (n.get("text","")+" "+n.get("content-desc","")).lower() for n in nodes), "A4 reset control not accessible"
                target="a4 reference calibration" if opening else "close a4 calibration"
                for n in nodes:
                    label=(n.get("text","")+" "+n.get("content-desc","")).lower()
                    if target not in label and not ("440.00 hz" in label and n.get("class")=="android.widget.Button"):
                        continue
                    coords=[int(v) for v in re.findall(r"\d+",n.get("bounds",""))]
                    if len(coords)==4 and coords[2]>coords[0] and coords[3]>coords[1]:
                        adb("shell","input","tap",str((coords[0]+coords[2])//2),str((coords[1]+coords[3])//2))
                        return
                raise AssertionError("Accessible A4 calibration toggle not found")
            tap_calibration(True)
            capture_editor("editor-settings",False)
            tap_calibration(False)
            adb("shell","settings","put","system","user_rotation","1")
            capture_editor("editor-landscape",True)
            exercise_menus("landscape")
            print("Native editor orientation screenshots PASS (emulator only; no audio)",flush=True)
        finally:
            for key,value in (("user_rotation",old_rotation),("accelerometer_rotation",old_auto)):
                if value in ("0","1","2","3"):
                    adb("shell","settings","put","system",key,value,check=False)

    finally:
        for name,args in [
            ("crash.txt",("logcat","-b","crash","-d")),
            ("exit-info.txt",("shell","dumpsys","activity","exit-info",package)),
            ("activities.txt",("shell","dumpsys","activity","activities")),
            ("logcat.txt",("logcat","-b","all","-d"))]:
            try:
                data=adb(*args,check=False)
                (out/name).write_bytes(data)
                if name in ("crash.txt","exit-info.txt"):
                    print(name,data.decode(errors="replace")[-18000:],flush=True)
            except Exception as err:
                print(name,err,flush=True)
        capture.terminate()
        try: capture.wait(timeout=5)
        except subprocess.TimeoutExpired: capture.kill();capture.wait()
