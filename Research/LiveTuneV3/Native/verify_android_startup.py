"""Actual emulator startup; retain full launch/crash evidence even if process dies."""
import pathlib, subprocess, sys, time, io, re
from PIL import Image
package = "com.xziel.apex.livetunev3research.r2"
out = pathlib.Path("v3-startup-evidence")
out.mkdir(exist_ok=True)
def adb(*args, check=True):
    return subprocess.run(["adb", *args], stdout=subprocess.PIPE, stderr=subprocess.STDOUT, check=check, timeout=90).stdout
adb("install", "-r", sys.argv[1])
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
