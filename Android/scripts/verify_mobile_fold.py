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
    if hasattr(image,"ocr_words"): return image.ocr_words
    buf = io.BytesIO()
    image.save(buf, format="PNG")
    proc = subprocess.run(["tesseract", "stdin", "stdout", "--psm", "11", "tsv"],
                          input=buf.getvalue(), capture_output=True, check=True)
    rows = csv.DictReader(io.StringIO(proc.stdout.decode()), delimiter="\t")
    image.ocr_words = [(r["text"].strip().lower(), int(r["left"]) + int(r["width"]) / 2,
             int(r["top"]) + int(r["height"]) / 2) for r in rows if r["text"].strip()]
    return image.ocr_words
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

import cv2
template = cv2.cvtColor(np.array(Image.open(Path(__file__).with_name("empty_taskbar_glyph.png"))), cv2.COLOR_RGB2GRAY)
def empty_orb(image):
    grey = cv2.cvtColor(np.array(image), cv2.COLOR_RGB2GRAY)
    return float(cv2.matchTemplate(grey,template,cv2.TM_CCOEFF_NORMED).max()) > .965

def badge(image):
    data = np.asarray(image,dtype=int)
    red = np.uint8(np.max(np.abs(data-[232,53,53]),axis=2)<22)
    _,_,stats,centres = cv2.connectedComponentsWithStats(red)
    for (_,_,w,h,area),(cx,cy) in zip(stats[1:],centres[1:]):
        if not (30<=w<=46 and 30<=h<=46 and area>600): continue
        x,y = round(cx-36),round(cy+36)
        if x<22 or y+20>=image.height: continue
        violet = data[y-18:y+18,x-18:x+18]
        if (np.max(np.abs(violet-[124,58,237]),axis=2)<30).sum()>50:
            return x,y

def word(image, name):
    return next(((x,y) for t,x,y in words(image) if t.strip(".,+:")==name),None)

def expect_fold(image,folded):
    labels = words(image)
    print("Headers",[(t,x,y) for t,x,y in labels if x<340],flush=True)
    # Full names disappear when the master and normal lanes become the narrow rail.
    assert bool(word(image,"drums") or word(image,"master") or word(image,"bass")) != folded
    assert not empty_orb(image) and not badge(image), "Empty taskbar must not be visible"

base=capture("01-portrait-expanded")
expect_fold(base,False)
drums = word(base,"drums")
assert drums
tap(44,220)
small=capture("02-portrait-folded")
expect_fold(small,True)
tap(40,drums[1])
tap(132,1566)
mix=capture("03-portrait-full-mixer")
p=np.asarray(mix).astype(int)
assert ((p[:,640,0]>210)&(p[:,640,1]<70)&(p[:,640,2]>75)).sum()>12, "Expected full-width gain rails"
tap(132,1566)
expect_fold(capture("04-portrait-back-to-rail"),True)
adb("shell","wm","size","1600x800")
time.sleep(4)
expect_fold(capture("05-landscape-folded"),True)
tap(44,144)
expect_fold(capture("06-landscape-expanded"),False)
tap(44,144)
expect_fold(capture("07-landscape-folded-again"),True)
adb("shell","wm","size","800x1600")
time.sleep(4)
tap(44,220)
expect_fold(capture("08-portrait-expanded-again"),False)
tap(*drums)
tap(400,1566)
fx=capture("09-fx-chain")
add=word(fx,"effect")
assert add
tap(*add)
picker=capture("10-picker")
delay=word(picker,"delay")
assert delay
tap(*delay)
time.sleep(2)

def editor_controls(image):
    # The host toolbar contains its own X and underscore, independent of
    # automation mode and of the effect's internal bypass controls.
    glyph = cv2.imread(str(Path(__file__).with_name("plugin_host_close.png")), cv2.IMREAD_COLOR)
    frame = cv2.cvtColor(np.array(image),cv2.COLOR_RGB2BGR)
    score = cv2.matchTemplate(frame,glyph,cv2.TM_CCOEFF_NORMED)
    _,best,_,(left,top) = cv2.minMaxLoc(score)
    assert best > .90, f"Expected host close glyph; score {best}"
    close=(left+glyph.shape[1]/2,top+glyph.shape[0]/2)
    return (close[0]-120,close[1]),close

editing=capture("11-plugin-editor")
minimise,close=editor_controls(editing)
tap(*minimise)
mini=capture("12-minimized-bubble")
orb=badge(mini)
assert orb,"Minimizing must put the plugin in the bubble"
tap(*orb)
menu=capture("13-window-list")
labels=words(menu)
print("Window list",labels,flush=True)
title=word(menu,"windows")
assert title
# Click the plugin row in the taskbar, below category and track group.
tap(title[0]+35,title[1]+180)
restored=capture("14-restored-with-bubble")
minimise,close=editor_controls(restored)
assert badge(restored),"Restored plugin editor must keep its taskbar"
tap(*close)
closed=capture("15-closed-last-plugin")
assert not badge(closed) and not empty_orb(closed),"X on last editor must hide the taskbar"
assert word(closed,"effect") or word(closed,"active"),"Expected FX chain after closing the editor"
print("PASS portrait and landscape folding, mixer round trip, empty, minimize, restore and close",flush=True)
