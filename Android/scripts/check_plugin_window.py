"""APEX on a fresh GitHub Android emulator. Exercise genuine touch and native FX."""
import argparse
from contextlib import ExitStack
import os
from pathlib import Path
import time
from zipfile import ZipFile

import numpy as np
from PIL import Image

from test_adaptive_window import PACKAGE, EVIDENCE, shell, adb, observe


def tap(x, y):
    print(f"Tap ({x}, {y})", flush=True)
    shell("input", "tap", str(int(x)), str(int(y)))


def frame(name, identity, delay=.6):
    time.sleep(delay)
    observe(name, 1792, 1280, identity)
    return np.asarray(Image.open(EVIDENCE / f"adaptive-{name}.png").convert("RGB"), dtype=np.int16)


def changes(a, b, threshold=22):
    return np.max(np.abs(a-b), axis=2) > threshold


def find_add_button(arranger, panel):
    # Bright white lettering in the lower part of the 334x408 dp FX panel.
    # The living seal/chain carry no white lettering between the two controls.
    # Locate the label rather than assuming the last detached panel position.
    white = (panel.min(axis=2)>178) & changes(arranger, panel)
    white[:495, :] = white[1140:, :] = False
    white[:, :375] = False
    ys, xs = np.where(white)
    if len(xs) < 130:
        raise RuntimeError("Missing Add Effect label on the FX panel")
    y = np.bincount(ys).argmax()
    group = xs[np.abs(ys-y)<22]
    x = int(np.median(group))
    if np.sum(np.abs(group-x)<115) < 130:
        raise RuntimeError("Cannot locate the FX button")
    return x, y


def find_close(editor, panel):
    # The host's 38x42 dp X pill draws 12 dp diagonals, 1.5 dp wide.
    # Check both bright diagonals and the dark surrounding background.
    region = np.s_[80:466, 1050:1750]
    light = (editor[region].min(axis=2)>158).astype(np.float32)
    changed = changes(editor[region],panel[region])
    score = np.zeros_like(light)
    for n in range(-8,9):
        for dx in (n, -n):
            score += np.roll(light,(n,dx),axis=(0,1))
        score -= np.roll(light,(n,0),axis=(0,1))*.65
        score -= np.roll(light,(0,n),axis=(0,1))*.65
    score[:10,:]=score[-10:,:]=score[:,:10]=score[:,-10:]=0
    score[~changed]=0
    y,x=np.unravel_index(score.argmax(),score.shape)
    print(f"Host X at ({x+1050}, {y+80}), diagonal score {score[y,x]}", flush=True)
    if score[y,x]<17:
        raise RuntimeError("Native editor X not found")
    return x+1050,y+80


def exercise_editor(identity):
    # Android landscape tablet at 240 dpi. Select Track 1 and open FX.
    tap(176,311)
    arranger = frame("editor-arranger",identity)
    tap(1648,1242)
    panel = frame("editor-chain",identity)
    tap(*find_add_button(arranger,panel))
    picker = frame("editor-picker",identity)
    # Noncompact ApexSelectionSheet: 560 dp high, 148 dp above a 48 dp list.
    # Skip Vocal Tune (Clips). The next entry is an ordinary native effect.
    if changes(panel[260:510,600:1250],picker[260:510,600:1250]).mean()<.15:
        raise RuntimeError("Missing Add Effect sheet")
    tap(855,550)
    opened = frame("editor-open",identity,1.8)
    x,y=find_close(opened,panel)
    host = np.s_[y-18:y+100, x-300:x+19]
    body = np.s_[y+60:y+277,780:1040]
    if changes(panel[body],opened[body],10).mean()<.25:
        raise RuntimeError("No plugin controls mounted")
    # Toggle Loop in the transport, outside all allowed floating bounds.
    loop = np.s_[1210:1275,475:546]
    tap(508,1243)
    after = frame("editor-outside-loop",identity)
    count = int(changes(opened[loop],after[loop]).sum())
    print("New loop-button pixels:",count,flush=True)
    if count<90:
        raise RuntimeError("Outside tap did not change the transport")
    if changes(opened[host],after[host]).mean()>.08 or changes(opened[body],after[body]).mean()>.18:
        raise RuntimeError("Outside tap dismissed the editor or changed its contents")
    if np.max(np.abs(np.array(find_close(after,panel))-[x,y]))>3:
        raise RuntimeError("Host X moved after an outside tap")
    # Bring up the floating Mixer underneath Auto Key. Its first two channel
    # strips occupy the previously dark area to the left of the editor.
    mixer_area = np.s_[170:1030,240:485]
    tap(1558,1242)
    mixed = frame("editor-outside-mixer",identity,1.5)
    mixer_changes = changes(after[mixer_area], mixed[mixer_area], 10).mean()
    print("New mixer channel pixels (%):",round(100*mixer_changes,1),flush=True)
    if mixer_changes < .12:
        raise RuntimeError("Mixer did not open behind the editor")
    if changes(opened[host],mixed[host]).mean()>.08 or changes(opened[body],mixed[body]).mean()>.18:
        raise RuntimeError("Opening Mixer covered or dismissed the editor")
    if np.max(np.abs(np.array(find_close(mixed,panel))-[x,y]))>3:
        raise RuntimeError("Host X moved after opening Mixer")
    # Close the host while Mixer remains raised. The old FX slot stays loaded.
    tap(x,y)
    closed = frame("editor-closed",identity)
    if changes(closed[host],mixed[host],10).mean()<.12 or changes(closed[body],mixed[body],10).mean()<.25:
        raise RuntimeError("Editor did not close via the host X")
    events = adb("logcat","-b","events","-d","-s","am_anr:I","am_crash:I")
    (EVIDENCE / "android-editor-events.log").write_text(events)
    if PACKAGE in events:
        print(events[-2400:],flush=True)
        raise RuntimeError("APEX crashed or stopped responding")
    print("PASS real Android touch toggled Loop and opened Mixer while native editor stayed visible, then X closed it",flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk",type=Path,required=True)
    apk = parser.parse_args().apk
    if os.getenv("GITHUB_ACTIONS")!="true" or not any(
        shell("getprop",p)=="1" for p in ("ro.kernel.qemu","ro.boot.qemu")):
        raise RuntimeError("Only a disposable GitHub Actions emulator may run this check")
    with ZipFile(apk) as package:
        package.getinfo("lib/x86_64/libjuce_jni.so")
    if "package:"+PACKAGE in shell("pm","list","packages").splitlines():
        raise RuntimeError("Refusing to replace an existing app")
    EVIDENCE.mkdir(exist_ok=True)
    with ExitStack() as undo:
        shell("settings","put","secure","immersive_mode_confirmations","confirmed")
        shell("wm","fixed-to-user-rotation","enabled")
        shell("input","keyevent","KEYCODE_WAKEUP")
        shell("wm","dismiss-keyguard")
        print(adb("install","--no-incremental","-g",str(apk.resolve())),flush=True)
        undo.callback(adb,"uninstall",PACKAGE)
        time.sleep(8)
        # Boot on the same compact cover as the adaptive-window test. Avoid a
        # second rotation and a tablet relaunch of Pixel Launcher during boot.
        shell("wm","size","720x1500")
        shell("wm","density","320")
        shell("wm","user-rotation","lock","0")
        print(shell("am","start","-W","-n",PACKAGE+"/.ApexImmersiveActivity"),flush=True)
        identity,_=observe("editor-start",720,1500,None)
        tap(652,394)  # Welcome close on the cover.
        time.sleep(1.25)
        shell("wm","size","1280x1792")
        shell("wm","density","240")
        shell("wm","user-rotation","lock","1")
        frame("editor-unfolded",identity,1.5)
        exercise_editor(identity)


if __name__=="__main__":
    main()
