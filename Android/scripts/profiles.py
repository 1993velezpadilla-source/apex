"""UI-only APEX graphics preference test for an empty API 33 emulator."""
import hashlib
import json
import os
from pathlib import Path
import re
import subprocess
import time

from PIL import Image

from test_project_cold_open import adb, nodes, screenshot, tap_node, wait

APP = "com.xziel.apex.mobileportrait"
OUT = Path("results")
# UI order and stable IDs, including the distinction between Auto and Lite.
CHOICES = [4, 6, 1, 2, 3]
QUALITY = {4: "Lite", 6: "Lite", 1: "Low", 2: "Medium", 3: "High"}


def shell(*args):
    return adb("shell", *args)


def tap(x, y):
    shell("input", "tap", str(x), str(y))
    time.sleep(.65)


def screen(name):
    path = OUT / (name + ".png")
    assert screenshot(path) == (720, 1500)
    return Image.open(path).convert("RGB")


def menu_rows(im):
    # Each row painted by ApexSelectionSheet has a 3x20 dp violet or native pink line.
    # Locate these in physical pixels, independent of the status bar inset.
    def near(x, y, rgb):
        return max(abs(a-b) for a, b in zip(im.getpixel((x, y)), rgb)) <= 6

    runs = []
    for y in range(380, 1200):
        if near(84, y, (174, 130, 244)) or near(84, y, (255, 56, 158)):
            if not runs or y != runs[-1][-1]+1:
                runs.append([])
            runs[-1].append(y)
    rows = [r[len(r)//2] for r in runs if 30 <= len(r) <= 44]
    if any(abs(b-a-96) > 2 for a, b in zip(rows, rows[1:])):
        return [], []
    # Check the highlighted background in the space before the item title.
    selected = [i for i, y in enumerate(rows) if near(97, y, (56, 37, 66))]
    return rows, selected


def startup(im):
    # The X on the startup card has the same shape in all visual profiles.
    return sum(min(im.getpixel((x, y))) > 135
               for x in range(638, 667) for y in range(337, 421)) >= 40


def header(im):
    return sum(min(im.getpixel((x, y))) > 155
               for x in range(557, 692, 2) for y in range(62, 158, 2)) >= 45


def wait_workspace(tag):
    def ready():
        im = screen(tag+"-pending")
        if min(im.getpixel((530, 760))) > 190:
            try:
                labels = nodes()
                if any("pixel launcher isn" in n.get("text", "").lower() for n in labels):
                    assert tap_node(labels, "Close app") or tap_node(labels, "Wait")
                    time.sleep(4)
            except (subprocess.CalledProcessError, subprocess.TimeoutExpired):
                pass
            return False
        if header(im):
            im.save(OUT/(tag+"-workspace.png"))
            return True
        if startup(im):
            im.save(OUT/(tag+"-startup.png"))
            tap(652, 392)
            time.sleep(1)
        return False
    wait(ready, 60, "the workspace with the normal Settings button")


def profiles(tag, expected):
    def sheet(name, count):
        rows, selection = menu_rows(screen(tag+"-"+name))
        return len(rows) == count and (rows, selection)
    tap(615, 124)
    rows, _ = wait(lambda: sheet("settings", 4), 12, "Settings menu")
    tap(360, rows[1])
    choices, selection = wait(lambda: sheet("graphics", 5), 12, "Graphics Quality menu")
    assert selection == [CHOICES.index(expected)], (tag, selection, expected)
    return choices


def log(tag):
    text = adb("logcat", "-d", "-s", "APEX_PROFILE:I", "AndroidRuntime:E")
    (OUT / (tag+".log")).write_text(text)
    return text


def launch(tag, expected):
    # Do not erase data between launches. The app must restore its own file.
    shell("am", "force-stop", APP)
    adb("logcat", "-c")
    shell("am", "start", "-W", "-n", APP+"/.ApexImmersiveActivity")
    pattern = r"ramMiB=(\d+) selected=(\d+) effective=(\w+)"
    match = wait(lambda: re.search(pattern, log(tag)), 60, "RAM and graphics restore")
    memory, selected, effective = match.groups()
    assert 3200 <= int(memory) <= 4096, memory
    assert (int(selected), effective) == (expected, QUALITY[expected]), match.group()
    print(tag, match.group(), flush=True)
    # High can prime the DAW before its boot animation ends.
    time.sleep(6)
    wait_workspace(tag)
    return dict(restart=tag, ramMiB=int(memory), selected=int(selected), effective=effective,
                pid=shell("pidof", APP))


def run():
    # Each choice is exercised through the visible menu, verified in the
    # app's save log, then inspected on a fresh launch of the same APK.
    history = []
    current = 4
    for i, requested in enumerate([1, 2, 3, 6, 4, None]):
        tag = f"{i}-{current}-{QUALITY[current]}"
        evidence = launch(tag, current)
        if history:
            assert history[-1]["pid"] != evidence["pid"]
        choices = profiles(tag, current)
        evidence["highlightedRow"] = CHOICES.index(current)
        if requested is not None:
            tap(360, choices[CHOICES.index(requested)])
            wanted = f"selected={requested} effective={QUALITY[requested]} saved=1"
            wait(lambda: wanted in log(tag), 12, "saved preference "+wanted)
            wait(lambda: header(screen(tag+"-changed")), 12, "return to workspace")
            assert shell("pidof", APP) == evidence["pid"]
            print("applied", wanted, flush=True)
            evidence["saved"] = requested
            current = requested
        assert APP not in adb("logcat", "-d", "-b", "events", "-s", "am_anr:I")
        history.append(evidence)
        (OUT/"history.json").write_text(json.dumps(history, indent=2))
    print("PASS 4 GB default Lite, all five Settings choices, five cold restarts", flush=True)


def main():
    assert os.getenv("GITHUB_ACTIONS") == "true" and shell("getprop", "ro.kernel.qemu") == "1"
    assert "package:"+APP not in shell("pm", "list", "packages").splitlines()
    OUT.mkdir()
    apk, = Path("new").rglob("*.apk")
    aapt = Path(os.environ["ANDROID_HOME"])/"build-tools/35.0.0/aapt"
    info = subprocess.check_output([aapt, "dump", "badging", apk], text=True)
    assert "package: name='"+APP+"'" in info and "native-code: 'x86_64'" in info
    (OUT/"package.txt").write_text(apk.name+"\n"+hashlib.sha256(apk.read_bytes()).hexdigest())
    (OUT/"memory.txt").write_text(shell("cat", "/proc/meminfo"))
    shell("settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
    shell("wm", "fixed-to-user-rotation", "enabled")
    shell("wm", "size", "720x1500")
    shell("wm", "density", "320")
    shell("wm", "user-rotation", "lock", "0")
    shell("input", "keyevent", "KEYCODE_WAKEUP")
    shell("wm", "dismiss-keyguard")
    shell("settings", "put", "system", "screen_off_timeout", "600000")
    assert "Success" in adb("install", "--no-incremental", "-g", str(apk))
    time.sleep(8)
    try:
        run()
    finally:
        log("last")
        screenshot(OUT/"last.png")


if __name__ == "__main__":
    main()
