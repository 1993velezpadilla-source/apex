"""Actual emulator startup check; no microphone permission or audio opening."""
import pathlib, subprocess, sys, time, io
from PIL import Image
package = "com.xziel.apex.livetunev3research.r2"
out = pathlib.Path("v3-startup-evidence")
out.mkdir(exist_ok=True)
def adb(*args):
    return subprocess.check_output(["adb", *args])
try:
    adb("install", "-r", sys.argv[1])
    adb("logcat", "-c")
    component = adb("shell", "cmd", "package", "resolve-activity", "--brief", package).decode().strip().splitlines()[-1]
    assert component.startswith(package + "/"), component
    adb("shell", "am", "start", "-W", "-n", component)
    for index in range(2):
        time.sleep(8)
        pid = adb("shell", "pidof", package).decode().strip()
        assert pid, "App process not alive"
        raw = adb("exec-out", "screencap", "-p")
        (out / f"startup-{index}.png").write_bytes(raw)
        im = Image.open(io.BytesIO(raw)).convert("RGB")
        w, h = im.size
        pixels = list(im.crop((w//10,h//5,w*9//10,h*4//5)).getdata())
        dark = sum(1 for r,g,b in pixels if abs(r-5)<=12 and abs(g-11)<=12 and abs(b-19)<=12)
        print("startup",index,"pid",pid,"background_fraction",dark/len(pixels))
        assert dark/len(pixels) > .25, "Expected painted APEX dark panel, not blank startup"
    print("Android startup screen PASS (emulator only)")
finally:
    (out/"logcat.txt").write_bytes(adb("logcat","-d","-t","3000"))
    (out/"activities.txt").write_bytes(adb("shell","dumpsys","activity","activities"))
