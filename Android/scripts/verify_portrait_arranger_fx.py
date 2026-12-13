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
def rails(image):
    data = np.array(image).astype(int)
    pink = np.max(np.abs(data - [255, 22, 141]), axis=2) < 15
    # Find the exact pink fill of the new horizontal fader inside the row.
    # Its left end sits to the right of M/S and pan, inside the track header.
    count = 0
    last = -5
    h, w = pink.shape
    for y in range(h // 8, h * 9 // 10):
        indices = np.flatnonzero(np.diff(np.r_[False, pink[y], False]))
        for x, end in zip(indices[::2], indices[1::2]):
            if w * .16 < x < w * .60 and end-x > w * .065 and w * .82 < end < w * .98:
                if y > last+1: count += 1
                last = y
                break
    return count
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
base = capture("01-arranger")
w,h = base.size
compact_master = next(((x,y) for word,x,y in words(base) if word.startswith("master") and x < w*.25), None)
assert compact_master, "Arranger Master label must be visible before opening Quick Mix"
drums = next(((x,y) for word,x,y in words(base) if word == "drums"), None)
assert drums, "Need a normal audio track in the launch session"
def word_position(image, match):
    return next((x,y) for t,x,y in words(image) if t.strip(".,").lower()==match)

def trim_bounds(image):
    labels = words(image)
    title = next((x,y) for t,x,y in labels if t=="trim" and y<image.height*.55)
    data = np.asarray(image).astype(int)
    bg = np.max(np.abs(data-[24,27,37]),axis=2)<2
    mask = Image.fromarray(np.uint8(bg)*255).copy()
    seed = (round(image.width/2), round(title[1]-30))
    assert bg[seed[1],seed[0]], "Trim header background must be visible"
    ImageDraw.floodfill(mask, seed, 128, border=0)
    yy,xx = np.nonzero(np.asarray(mask)==128)
    return (int(xx.min()),int(yy.min()),int(xx.max())+1,int(yy.max())+1)

def reset_visible(image, bounds):
    left,top,right,bottom = bounds
    crop = image.crop((round(right-(right-left)*.35),round(top+(bottom-top)*.60),right,bottom))
    crop = crop.resize((crop.width*2,crop.height*2))
    buf = io.BytesIO()
    crop.save(buf,format="PNG")
    result = subprocess.run(["tesseract","stdin","stdout","--psm","6"],
                            input=buf.getvalue(),capture_output=True,check=True)
    text = result.stdout.decode().lower()
    print("Reset button crop OCR",text,flush=True)
    return "reset" in text

tap(w*.213,drums[1])
arranger_menu = capture("01a-arranger-track-menu")
print("arranger menu", words(arranger_menu), flush=True)
tap(*word_position(arranger_menu,"trim"))
time.sleep(1)
trim = capture("01b-trim-centred")
bounds = trim_bounds(trim)
print("portrait trim bounds",bounds, flush=True)
assert bounds[0]>0 and bounds[2]<w and bounds[1]>h*.10 and bounds[3]<h*.91
assert abs((bounds[0]+bounds[2])/2-w/2)<12, "New portrait Trim must be centred"
assert reset_visible(trim,bounds), "Reset button must be visible"
header = word_position(trim,"trim")
adb("shell","input","swipe",round(header[0]),round(header[1]),round(header[0]+40),round(header[1]+45),600)
time.sleep(1)
moved = capture("01c-trim-dragged")
next_bounds = trim_bounds(moved)
assert next_bounds != bounds, "Dragging the header must move the Trim panel"
assert next_bounds[0]>0 and next_bounds[2]<w and next_bounds[3]<h*.91
adb("shell","settings","put","system","user_rotation","1")
time.sleep(4)
landscape = capture("01d-trim-landscape")
lb = trim_bounds(landscape)
print("landscape trim bounds",lb,flush=True)
assert landscape.width>landscape.height and lb[0]>0 and lb[2]<landscape.width
assert lb[1]>0 and lb[3]<landscape.height
assert reset_visible(landscape,lb), "Landscape Reset button must be visible"
adb("shell","settings","put","system","user_rotation","0")
time.sleep(4)
portrait_again = capture("01e-trim-portrait-again")
pb = trim_bounds(portrait_again)
tap(pb[2]-58,pb[1]+46)
base = capture("01f-arranger-trim-closed")
assert not any(t=="vu" for t,x,y in words(base)), "Close must dismiss Trim"
tap(*drums)
tap(w/6,h*.979)
time.sleep(2)
mixed = capture("02-inline-mixer")
labels = words(mixed)
print("inline screen", labels, flush=True)
assert rails(mixed) >= rails(base) + 2, "Mixer tap must reveal horizontal faders"
assert any(word.startswith("master") and x < w*.24 and abs(y-compact_master[1]) < h*.035 for word,x,y in labels), "Master fader must occupy the existing Master lane"
assert not any(word == "mixer" and h*.13 < y < h*.88 for word,x,y in labels), "Floating Mixer title is visible"
# The overflow button shares the gain rail's centreline on the same track.
data = np.asarray(mixed).astype(int)
pink = np.max(np.abs(data - [255,22,141]), axis=2) < 15
scan = np.flatnonzero(pink[:,round(w*.76)])
groups = np.split(scan, np.flatnonzero(np.diff(scan)>1)+1)
row_centres = [float(g.mean()) for g in groups if len(g)>=3 and h*.12<g.mean()<h*.90]
assert len(row_centres)>=2, "Expected the Master and an audio track fader"
tap(w*.075, row_centres[1])
wheel = capture("02b-track-controls")
print("wheel", words(wheel), flush=True)
def word_position(image, match):
    return next((x,y) for t,x,y in words(image) if t.strip(".,").lower()==match)

record = word_position(wheel, "record")
tap(*record)
assert rails(capture("02b-arm-changed")) == rails(mixed), "Arming must return to the mixer"
tap(w*.075, row_centres[1])
armed = capture("02b-arm-state")
x,y = map(round,record)
area = (x-85,y-19,x+102,y+19)
changed = np.any(np.abs(np.asarray(armed.crop(area), dtype=int)
                     - np.asarray(wheel.crop(area), dtype=int))>40, axis=2)
assert changed.sum() > 15, "Record Arm must update its wheel selection"
tap(*word_position(armed, "automation"))
time.sleep(1)
modes = capture("02c-automation")
mode_words = words(modes)
print("automation", mode_words, flush=True)
assert any(t.strip(".,") in ("latch", "touch", "write", "read") for t,x,y in mode_words), "Automation mode choices must open from the row"
tap(*word_position(modes,"write"))
assert rails(capture("02d-write-selected")) == rails(mixed), "Selecting Write must return to the mixer"
tap(w/6,h*.979)
compact = capture("03-compact-again")
assert rails(compact) == rails(base), "Second Mixer tap must restore compact track headers"
tap(*drums)
tap(w/2,h*.979)
add = None
for attempt in range(10):
    fx = capture("04-fx-with-mixer-closed")
    labels = words(fx)
    add = next(((x,y) for word,x,y in labels if word.strip("+.")=="effect"), None)
    if add: break
    time.sleep(1)
print("fx screen", labels, flush=True)
assert add, "Independent FX panel must expose Add Effect when mixer is closed"
tap(*add)
time.sleep(3)
selector = capture("05-plugin-selector")
labels = words(selector)
print("selector screen", labels, flush=True)
vocab = " ".join(word for word,x,y in labels)
assert ("search" in vocab or "vendor" in vocab) and ("third" in vocab or "results" in vocab), "Expected searchable FX picker"
print("PASS: inline mixer, close, independent FX, searchable picker")
