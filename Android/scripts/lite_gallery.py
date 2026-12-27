"""Audit the shipped native editor picker on a clean Actions emulator."""
import os
import json
import time
from pathlib import Path
import sys
import subprocess
from zipfile import ZipFile
import numpy as np
from PIL import Image
import test_adaptive_window as win
from check_plugin_window import tap, find_add_button, changes
from run_ui_runtime_benchmark import capture_low_end_profile

# Each token identifies exactly one stock native effect in PluginPickerSheet,
# including Transfer for the native Vocal Tune instance (not a clip action).
PLUGINS = [
    ("G10", "g10"), ("Opto-2A", "opto"), ("Delay", "delay"),
    ("Precision-G", "precision%sg"), ("Still-Voice", "still"),
    ("Bloom-Chorus", "bloom"), ("Vocal-Tune", "transfer"),
    ("Prism-EQ", "prism"), ("Precision-C", "precision%sc"), ("Reverie", "reverie"),
    ("Crest-Repair", "crest"), ("Auto-Key", "auto"), ("Flux-Flanger", "flux"), ("Live-Tune-V3", "live%stune"),
    ("Preamp","preamp"), ("D-SER","esser"), ("Halo-Wide","halo"),
    ("Room-Lift","room%slift"), ("De-click","click"), ("Limiter","limiter"), ("Genesis","genesis")
]
pkg = win.PACKAGE = "com.xziel.apex.lite"
out = win.EVIDENCE
shell = win.shell
adb = win.adb
idx = int(sys.argv[1])
apk, = Path("tested-apk").rglob("*.apk")
if os.getenv("GITHUB_ACTIONS") != "true" or not any(shell("getprop", k) == "1" for k in ("ro.kernel.qemu","ro.boot.qemu")):
    raise RuntimeError("Fresh GitHub emulator required")
if "package:" + pkg in shell("pm", "list", "packages").splitlines():
    raise RuntimeError("Refusing to replace an installed package")
with ZipFile(apk) as z:
    z.getinfo("lib/x86_64/libjuce_jni.so")
out.mkdir(exist_ok=True)
capture_low_end_profile(out, 4096)
shell("settings","put","secure","immersive_mode_confirmations","confirmed")
shell("settings","put","secure","show_ime_with_hard_keyboard","0")
shell("wm","fixed-to-user-rotation","enabled")
shell("input","keyevent","KEYCODE_WAKEUP")
shell("wm","dismiss-keyguard")
print(adb("install","--no-incremental","-g",str(apk.resolve())), flush=True)
time.sleep(7)
results = {}
def rotate(phone, turn):
    global width, height
    w,h,dpi = (720,1500,320) if phone else (1280,1792,240)
    if not shell("wm","size").endswith(f"{w}x{h}"):
        shell("wm","size",f"{w}x{h}")
        shell("wm","density",str(dpi))
    shell("wm","user-rotation","lock",str(turn))
    width, height = (h,w) if turn else (w,h)
    time.sleep(2)
    # The emulated display sometimes stays in portrait after a density
    # change. Read the physical display orientation before testing the app.
    # The same app, Activity, native peer and screenshot checks still apply.
    for n in range(4):
        state = [v.strip() for v in shell("dumpsys","input").splitlines() if "SurfaceOrientation:" in v]
        print("Requested rotation",turn, "device reports", state, flush=True)
        if not state or state[0].endswith(str(turn)):
            break
        time.sleep(1)
        shell("wm","fixed-to-user-rotation","enabled")
        shell("wm","user-rotation","lock",str(turn))
        time.sleep(2.0)
def grab(label, delay=.4):
    global identity
    time.sleep(delay)
    try:
        identity, peer = win.observe(name+"-"+label,width,height,identity)
    except subprocess.TimeoutExpired as ex:
        if "dumpsys" not in ex.cmd:
            raise
        identity, peer = win.observe(name+"-"+label,width,height,identity)
    image = np.asarray(Image.open(out / f"adaptive-{name}-{label}.png").convert("RGB"),dtype=np.int16)
    if (image.max(2)>140).sum()<700:
        raise RuntimeError(f"Blank screen in {name} {label}")
    return image
failed=[]
groups=[PLUGINS[i:i+3] for i in range(0, len(PLUGINS), 3)]
for num,(name,query) in enumerate(groups[idx]):
    try:
        print("Opening",name,flush=True)
        rotate(False,1)
        if num:
            # Only the validation package installed above on this new runner.
            shell("am","force-stop",pkg)
            if shell("pm","clear",pkg) != "Success":
                raise RuntimeError("Could not reset test project")
            shell("pm","grant",pkg,"android.permission.RECORD_AUDIO")
        identity = None
        print(shell("am","start","-W","-n",pkg+"/.ApexImmersiveActivity"),flush=True)
        grab("start")
        tap(190,1100)
        time.sleep(1)
        # The track overflow button selects its track and explicitly opens
        # the wheel. Close the wheel before tapping the FX launcher.
        tap(373,196)
        grab("radial", .7)
        tap(1060,700)
        base=grab("arranger", .7)
        tap(1648,1242)
        fx=grab("fx",1.75)
        try:
            add = find_add_button(base,fx)
        except RuntimeError:
            fx=grab("fx-retry",3)
            add=find_add_button(base,fx)
        tap(*add)
        picker=grab("picker")
        tap(820,334)
        time.sleep(.9)
        shell("input","text",query)
        time.sleep(.85)
        filtered=grab("filtered")
        # First match, independent of list order. The 560 dp panel at
        # 240 dpi begins at y=220 and the first 48 dp row at y=442.
        tap(807,474)
        opened=grab("tablet-landscape",2.25)
        report=dict(query=query,activity=identity,
                    filter_pixels=int(changes(picker[450:912],filtered[450:912]).sum()),
                    editor_pixels=int(changes(base,opened).sum()))
        results[name]=report
        rotate(False,0)
        grab("tablet-portrait")
        rotate(True,0)
        grab("phone-portrait")
        rotate(True,1)
        grab("phone-landscape")
        print(name,report,flush=True)
        if report["filter_pixels"] < 1000 or report["editor_pixels"] < 13000:
            raise RuntimeError("Missing UI change for "+name)
        (out/"rotations.json").write_text(json.dumps(results,indent=2))
    except Exception as e:
        print("ERROR",name,repr(e),flush=True)
        failed.append(name)
        if len(failed)>=2 and not results:
            break
if pkg in adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I"):
    raise RuntimeError("APEX Lite crashed or stopped responding")
if failed:
    raise RuntimeError(failed)
