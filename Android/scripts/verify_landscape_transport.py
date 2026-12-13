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
portrait = capture("01-portrait")
adb("shell","wm","size","1600x800")
time.sleep(4)
screen = capture("02-landscape-arranger")
w,h = screen.size
assert w > h
# History controls are mirrored arrows with the same inactive ink. A collapsed
# window bubble previously painted thousands of grey pixels over the left one.
for centre in (76,196):
    history = np.asarray(screen.crop((centre-43,h-85,centre+43,h-14)))[:,:,:3]
    ink = ((history.max(axis=2)>24)&(history.max(axis=2)<150)).sum()
    print("Visible history glyph",centre,int(ink),flush=True)
    assert 160 < ink < 1200, "Undo/Redo must be visible and clear of the floating taskbar"

labels = words(screen)
print("Landscape labels", labels, flush=True)
def region_has(labels, text, xmin, ymin, xmax, ymax):
    return any(text in t and xmin <= x <= xmax and ymin <= y <= ymax for t,x,y in labels)
assert region_has(labels,"master",0,0,w*.28,h*.70)
assert region_has(labels,"mixer",w*.65,h*.86,w,h)
assert region_has(labels,"bpm",w*.53,0,w,h*.15)
# Enter the same Tools launcher as portrait. Landscape must open on Transport.
tap(w-52,44)
panel = capture("03-landscape-tools")
labels = words(panel)
print("Transport page",labels,flush=True)
assert any("loop" in t or "automation" in t or "signature" in t for t,x,y in labels)
close = next((x,y) for t,x,y in labels if "close" in t and x>w/2)
tap(*close)
closed = capture("04-landscape-arranger")
assert region_has(words(closed),"mixer",w*.65,h*.86,w,h)
# Exercise playback via the real transport and verify the clock advances.
slot = 60
start = (800 - 6*slot)//2
tap(2*(start + 1.5*slot),h-48)
time.sleep(2)
playing = capture("05-landscape-play")
tap(2*(start + 2.5*slot),h-48)
clock = (round(w*.58),0,round(w*.72),round(h*.105))
assert np.any(np.asarray(playing.crop(clock)) != np.asarray(closed.crop(clock))), "Clock did not advance"
adb("shell","wm","size","800x1600")
time.sleep(3)
again = capture("06-portrait")
assert region_has(words(again),"mixer",0,again.height*.88,again.width*.4,again.height)
print("PASS landscape arranger, transport tools, playback clock and portrait restoration",flush=True)
