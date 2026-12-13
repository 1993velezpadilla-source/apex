"""Verify the release APK on a disposable Android emulator and keep its screenshots."""
import csv
import io
from pathlib import Path
import subprocess
import time
from PIL import Image, ImageDraw
import numpy as np

out = Path("evidence")
out.mkdir(exist_ok=True)
def adb(*args):
    return subprocess.check_output(["adb", *map(str, args)])
def tap(x, y):
    adb("shell", "input", "tap", round(x), round(y))
    time.sleep(1)
def capture(name):
    image = Image.open(io.BytesIO(adb("exec-out", "screencap", "-p"))).convert("RGB")
    image.save(out / (name + ".png"))
    return image
def words(image):
    buf = io.BytesIO()
    image.save(buf, format="PNG")
    proc = subprocess.run(["tesseract", "stdin", "stdout", "--psm", "11", "tsv"],
                          input=buf.getvalue(), capture_output=True, check=True)
    rows = csv.DictReader(io.StringIO(proc.stdout.decode()), delimiter="\t")
    return [(r["text"].strip().lower(), int(r["left"]) + int(r["width"]) / 2,
             int(r["top"]) + int(r["height"]) / 2) for r in rows if r["text"].strip()]
if adb("shell", "getprop", "ro.kernel.qemu").strip() != b"1":
    raise RuntimeError("Requires a disposable emulator")
abi = adb("shell", "getprop", "ro.product.cpu.abilist").decode().strip()
print("Emulator ABI list", abi, flush=True)
if "arm64-v8a" not in abi:
    raise RuntimeError("This emulator image cannot load the ARM64 APK")
adb("shell","wm","size","800x1600")
adb("shell","wm","density","320")
adb("shell","settings","put","system","accelerometer_rotation","0")
adb("shell","settings","put","system","user_rotation","0")
adb("shell","settings","put","secure","immersive_mode_confirmations","confirmed")
# Same cold-boot handling as APEX Android UI Runtime Benchmark. Only the
# disposable emulator launcher is stopped; keep the APEX process untouched.
packages = adb("shell","pm","list","packages").decode().splitlines()
for launcher in ("com.google.android.apps.nexuslauncher","com.android.launcher3"):
    if "package:" + launcher in packages:
        adb("shell","am","force-stop",launcher)
        adb("shell","pm","disable-user","--user","0",launcher)
adb("shell","input","keyevent","KEYCODE_WAKEUP")
adb("shell","wm","dismiss-keyguard")
apk = next(Path("release").glob("*.apk"))
adb("install","-g",apk)
package = next(s.split(":", 1)[1] for s in adb("shell","pm","list","packages").decode().splitlines()
               if s.startswith("package:com.xziel.apex."))
activity = adb("shell","cmd","package","resolve-activity","--brief",package).decode().strip().splitlines()[-1]
def start_app():
    adb("shell","input","keyevent","KEYCODE_WAKEUP")
    adb("shell","wm","dismiss-keyguard")
    print(adb("shell","am","start","-W","-n",activity).decode(), flush=True)

def focus():
    return [line.strip() for line in adb("shell","dumpsys","window","windows").decode().splitlines()
            if "mCurrentFocus" in line or "mFocusedApp" in line]

start_app()
for attempt in range(50):
    image = capture("startup")
    hits = words(image)
    if attempt in (4,12,24,40):
        foreground = focus()
        print("Startup focus", foreground, flush=True)
        crashes = adb("logcat","-b","crash","-d").decode(errors="replace")
        if package in crashes:
            raise RuntimeError(crashes[-5000:])
        if not any(package in line for line in foreground):
            start_app()
    project = next(((x,y) for word,x,y in hits if word=="new"), None)
    close_system = next(((x,y) for word,x,y in hits if word == "close"),None)
    if close_system and any(word in ("responding","launcher") for word,x,y in hits):
        tap(*close_system)
        continue
    if project:
        # Dismiss Welcome with X to retain the production demo session.
        tap(image.width*.895, image.height*.183)
        time.sleep(2)
        continue
    if any(word == "mixer" and y > image.height*.90 for word,x,y in hits): break
    time.sleep(2)

def ocr(image, box):
    buf = io.BytesIO()
    image.crop(box).save(buf,format="PNG")
    return subprocess.run(["tesseract","stdin","stdout","--psm","6"],input=buf.getvalue(),
                          capture_output=True,check=True).stdout.decode().lower()

def page_text(label,w,h,rows):
    image = capture(label)
    half_height = 64+48*rows
    text = ocr(image,(w//2-315,h//2-half_height+3,w//2+315,h//2+half_height-3))
    print(label,text,flush=True)
    return text

def sheet_tap(w,h,rows,row):
    tap(w/2,h/2-(64+48*rows)+108+48+96*row)

def close_sheet(w,h,rows):
    tap(w/2+242,h/2-(64+48*rows)+64)

for w,h in [(800,1600),(1600,800)]:
    adb("shell","wm","size",f"{w}x{h}")
    time.sleep(3)
    layout = "portrait" if h>w else "landscape"
    base = capture(layout+"-arranger")
    menu_w = w if h>w else 928
    header = ocr(base,(0,0,menu_w,88))
    print(layout,"header",header,flush=True)
    assert "project" in header and "settings" in header
    assert all(word not in header.split() for word in ("edit","view","track","clip","file"))
    if w>h:
        pixels = np.asarray(base).astype(int)
        # Master starts at 44 (top header) + 64 (tracks/toolbar/ruler) dp.
        # The same zero point drives the lane on the timeline.
        pink = (pixels[180:250,0:14,0]>200)&(pixels[180:250,0:14,1]<90)
        rows = np.flatnonzero(pink.sum(axis=1)>5)
        print("Master origin",180+rows[0],flush=True)
        assert abs(int(180+rows[0])-216)<=3
        assert np.any(pixels[97:170,415:505,0]>210), "Clip toolbar must remain visible"
    tap(menu_w-312,44)
    actions=page_text(layout+"-project",w,h,6)
    for word in ("new","open","save","import","export"): assert word in actions
    close_sheet(w,h,6)
    tap(menu_w-108,44)
    options=page_text(layout+"-settings",w,h,2)
    assert "audio device" in options and "project settings" in options
    assert "preferences" not in options
    sheet_tap(w,h,2,1)
    assert "reset project" in page_text(layout+"-project-settings",w,h,1)
    close_sheet(w,h,1)
    tap(menu_w-108,44)
    sheet_tap(w,h,2,0)
    time.sleep(2)
    device=capture(layout+"-audio-device")
    panel_w=min(460,w//2-16)
    left=w//2-panel_w
    top=h//2-352
    controls=ocr(device,(left,top,w-left,h-top))
    print("Device controls",controls,flush=True)
    assert "apply" in controls or "sample rate" in controls or "buffer" in controls
    tap(w-left-50,top+42)
    time.sleep(1)
    restored=capture(layout+"-restored")
    assert "audio device" not in ocr(restored,(left,top,w-left,h-top))
print("PASS mobile project actions, two settings entries, both settings destinations and compact track origin",flush=True)
