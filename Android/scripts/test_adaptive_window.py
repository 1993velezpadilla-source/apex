#!/usr/bin/env python3
"""Resize one mounted APEX activity on a fresh CI emulator, using the x86_64 preview.

These are viewport and density simulations, not a physical hinge or Android split task.
"""
from __future__ import annotations

import argparse
from contextlib import ExitStack
import json
import os
from pathlib import Path
import re
import shlex
import struct
import subprocess
import time
import xml.etree.ElementTree as ET
from zipfile import ZipFile

PACKAGE = "com.xziel.apex.mobileportrait"
EVIDENCE = Path("android-ui-runtime-evidence")
# Natural portrait surface in pixels, emulator density (dpi), display rotation.
CASES = (
    ("cover", 720, 1500, 320, 0),
    ("unfolded", 1200, 1600, 320, 1),
    ("tablet", 1280, 1792, 240, 0),
    ("tablet-landscape", 1280, 1792, 240, 1),
    ("narrow-window", 660, 1200, 320, 0),
    ("cover-again", 720, 1500, 320, 0),
)


def adb(*args, binary=False):
    reply = subprocess.run(["adb", *args], stdout=subprocess.PIPE, check=True, timeout=45)
    return reply.stdout if binary else reply.stdout.decode(errors="replace").strip()


def shell(*args):
    # adb joins the command for the remote shell. Preserve empty saved
    # settings as an argument, which is different from a missing setting.
    return adb("shell", *(shlex.quote(arg) for arg in args))


def inspect_activity(top, width, height):
    # API 35 dumps the Java Activity's identity separately from its activity record.
    # Require the real JUCE peer to have resized, not only the virtual display.
    for block in re.split(r"(?m)^\s*ACTIVITY\s+", top):
        header = block.partition("\n")[0]
        if not header.startswith(PACKAGE + "/") or "ApexImmersiveActivity" not in header:
            continue
        pid = re.search(r"\bpid=(\d+)", header)
        instance = re.search(r"Local Activity ([0-9a-fA-F]+) State:", block)
        if not pid or not instance or "mResumed=true mStopped=false" not in block:
            continue
        views = re.findall(r"ComponentPeerView\{[^\n}]*? (-?\d+),(-?\d+)-(\d+),(\d+)", block)
        for coords in views:
            x, y, right, bottom = map(int, coords)
            w, h = right - x, bottom - y
            # Allow system insets and rounding, but not an old or letterboxed peer.
            if width * .90 <= w <= width + 2 and height * .90 <= h <= height + 2:
                return (pid[1], instance[1]), (w, h)
    return None


def wait_for_emulator_launcher():
    # The disposable Pixel 6 image can put its own launcher ANR on top
    # of the running DAW during a cold-boot resize. Only use the system
    # Wait button for this specific launcher. Never dismiss an APEX ANR.
    xml = shell("uiautomator", "dump", "/dev/tty")
    end = xml.find("</hierarchy>")
    if end == -1 or "Pixel Launcher" not in xml:
        return False
    tree = ET.fromstring(xml[xml.index("<hierarchy"):end + len("</hierarchy>")])
    for node in tree.iter("node"):
        if node.get("resource-id") != "android:id/aerr_wait" or node.get("text") != "Wait":
            continue
        x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.get("bounds", "")))
        if "Application Not Responding: com.google.android.apps.nexuslauncher}" not in shell("dumpsys", "window"):
            return False
        print("Waiting for Pixel Launcher after emulator cold boot", flush=True)
        shell("input", "tap", str((x1+x2)//2), str((y1+y2)//2))
        return True
    return False


def observe(name, width, height, previous):
    deadline = time.monotonic() + (60 if previous is None else 30)
    last = ""
    waited = False
    while time.monotonic() < deadline:
        time.sleep(.7)
        window = shell("dumpsys", "window")
        focus = re.search(r"mCurrentFocus=([^\n]+)", window)
        if not previous and not waited and focus and focus[1].endswith(
                "Application Not Responding: com.google.android.apps.nexuslauncher}"):
            waited = wait_for_emulator_launcher()
            continue
        if not focus or PACKAGE + "/" not in focus[1]:
            last = "waiting for APEX focus, current " + (focus[1] if focus else "none")
            continue
        top = shell("dumpsys", "activity", "top")
        state = inspect_activity(top, width, height)
        if state is None:
            last = "\n".join(line for line in top.splitlines()
                             if any(key in line for key in ("ApexImmersiveActivity",
                                "Local Activity ", "mResumed=", "ComponentPeerView{")))[:1000]
            continue
        key, peer = state
        if previous and key != previous:
            raise RuntimeError(f"{name}: APEX restarted {previous} -> {key}")
        if not previous:
            boot = adb("logcat", "-d", "--pid=" + key[0], "-v", "raw", "APEX_ANDROID_BOOT:I", "*:S")
            if "mounted window=" not in boot:
                last = "waiting for the native DAW to mount"
                continue
            time.sleep(1.5)  # Allow the startup panel to finish its initial fade.
        image = adb("exec-out", "screencap", "-p", binary=True)
        if (not image.startswith(b"\x89PNG\r\n\x1a\n") or len(image) < 4096
                or struct.unpack_from(">II", image, 16) != (width, height)):
            last = "waiting for the resized display to paint"
            continue
        (EVIDENCE / f"adaptive-{name}.png").write_bytes(image)
        return key, peer
    (EVIDENCE / f"failed-{name}.png").write_bytes(adb("exec-out", "screencap", "-p", binary=True))
    logs = adb("logcat", "-d", "-v", "threadtime", "-t", "1600")
    (EVIDENCE / "emulator.log").write_text(logs)
    crash = adb("logcat", "-b", "crash", "-d")
    print(crash[-4000:], flush=True)
    raise RuntimeError(f"{name}: no focused {width}x{height} APEX surface. {last}")


def check_surface(name, image, width, height, density):
    # A resized native peer alone does not show whether the live DAW filled
    # its safe margins. Check straight edge segments, allowing a camera
    # cutout and one pixel of logical/physical rounding.
    pixels = subprocess.run([
        "ffmpeg", "-v", "error", "-i", "pipe:0", "-frames:v", "1",
        "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"],
        input=image, stdout=subprocess.PIPE, timeout=15, check=True).stdout
    if len(pixels) != width * height * 3:
        raise RuntimeError(f"{name}: unexpected screencap dimensions")

    def peak(x, y):
        idx = (y * width + x) * 3
        return max(pixels[idx:idx+3])

    def coverage(length, sample):
        steps = range(length // 8, length * 7 // 8, 2)
        return round(100 * sum(sample(i) >= 5 for i in steps) / len(steps))

    edges = dict(top=coverage(width, lambda x: peak(x, 1)),
                 bottom=coverage(width, lambda x: peak(x, height - 2)),
                 left=coverage(height, lambda y: peak(1, y)),
                 right=coverage(height, lambda y: peak(width - 2, y)))
    if min(edges.values()) < 70:
        raise RuntimeError(f"{name}: blank screen edge, coverage (%) {edges}")
    report = dict(display_px=[width, height], density_dpi=density, edge_coverage_pct=edges)
    if width > height and name.endswith("arranger"):
        # Distinguish the real metal chassis of the first track from a
        # painted lane extension. Skip the toolbar and stay above the notch.
        scale = density / 160
        rows = range(round(92 * scale), min(round(155 * scale), height // 2))
        first = next((x for x in range(round(120 * scale))
                      if sum(peak(x, y) > 45 for y in rows) >= 2), None)
        if first is None or first > 4 * scale:
            raise RuntimeError(f"{name}: first track frame is inset by {first} px")
        report["track_frame_left_px"] = first
    return report


def toolbar_markers(image, width, density):
    # These two profiles have one 44dp menu row. Read only the 44dp tool
    # strip. ffmpeg is already installed by both Android runtime jobs.
    scale = density / 160
    top, bottom = round(46 * scale), round(86 * scale)
    pixels = subprocess.run([
        "ffmpeg", "-v", "error", "-i", "pipe:0", "-vf", f"crop=iw:{bottom-top}:0:{top}",
        "-frames:v", "1", "-f", "rawvideo", "-pix_fmt", "rgb24", "pipe:1"],
        input=image, stdout=subprocess.PIPE, timeout=15, check=True).stdout
    if len(pixels) != width * (bottom-top) * 3:
        raise RuntimeError("Cannot decode APEX toolbar screenshot")
    # The peer can fill the display while a black parent still surrounds
    # the DAW. Measure both outer 4dp strips in the toolbar, away from the
    # camera. Ignore one rounding pixel and tolerate localized occlusion.
    rows = bottom - top
    edge_width = round(4 * scale)
    coverage = []
    for x0 in (1, width - 1 - edge_width):
        painted = 0
        for y in range(rows):
            for x in range(x0, x0 + edge_width):
                k = 3 * (y * width + x)
                # Even the dark APEX toolbar is RGB (5, 7, 12).
                if max(pixels[k:k+3]) >= 5:
                    painted += 1
        coverage.append(round(100 * painted / (rows * edge_width)))
    # In the untouched Magenta session, Select is filled, the playhead is
    # a narrow vertical line, and the add glyphs are small crosses. Ignore
    # antialiasing and other colors rather than comparing entire screenshots.
    columns = [0] * (width + 1)
    for i in range(0, len(pixels), 3):
        r, g, b = pixels[i:i+3]
        if r > 175 and g < 75 and 75 < b < 165:
            columns[(i//3) % width] += 1
    crosses, selections = [], []
    start = 0
    for end, count in enumerate(columns):
        if count:
            continue
        span = (end - start) / scale
        if 4 <= span <= 14 and 4 * scale <= max(columns[start:end]) <= 14 * scale:
            crosses.append((start+end)//2)
        elif span >= 16:
            selections.append(start)
        start = end+1
    if not selections:
        raise RuntimeError("No active Select tool on the landscape toolbar")
    return coverage, selections[0], crosses


def check_landscape_toolbar(name, image, width, density):
    coverage, selected, crosses = toolbar_markers(image, width, density)
    print(f"{name}: toolbar painted left/right (%) {coverage}", flush=True)
    if min(coverage) < 70:
        raise RuntimeError(f"{name}: blank landscape border, left/right coverage (%) {coverage}")
    return selected, crosses


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk", required=True, type=Path)
    args = parser.parse_args()
    if os.getenv("GITHUB_ACTIONS") != "true" or not any(
            shell("getprop", prop) == "1" for prop in ("ro.kernel.qemu", "ro.boot.qemu")):
        raise RuntimeError("Only a disposable GitHub Actions emulator may run this check")
    with ZipFile(args.apk) as apk:
        apk.getinfo("lib/x86_64/libjuce_jni.so")
    aapt = Path(os.environ["ANDROID_HOME"]) / "build-tools/35.0.0/aapt"
    badging = subprocess.check_output([aapt, "dump", "badging", args.apk], text=True)
    if f"package: name='{PACKAGE}'" not in badging:
        raise RuntimeError("Expected the APEX emulator preview")
    if "package:" + PACKAGE in shell("pm", "list", "packages").splitlines():
        raise RuntimeError("Refusing to replace an installed app")

    EVIDENCE.mkdir(exist_ok=True)
    with ExitStack() as undo:
        for option in ("size", "density"):
            saved = shell("wm", option)
            match = re.search(r"Override " + option + r": (\S+)", saved)
            undo.callback(shell, "wm", option, match[1] if match else "reset")
        rotation = shell("wm", "user-rotation")
        fixed = shell("wm", "fixed-to-user-rotation")
        undo.callback(shell, "wm", "fixed-to-user-rotation", fixed)
        undo.callback(shell, "wm", "user-rotation", *rotation.split())
        if rotation == "free":
            saved_rotation = shell("settings", "get", "system", "user_rotation")
            if saved_rotation in ("0", "1", "2", "3"):
                undo.callback(shell, "wm", "user-rotation", "lock", saved_rotation)
            elif saved_rotation == "null":
                undo.callback(shell, "settings", "delete", "system", "user_rotation")
        key = "immersive_mode_confirmations"
        original = shell("settings", "get", "secure", key)
        if original == "null":
            undo.callback(shell, "settings", "delete", "secure", key)
        else:
            undo.callback(shell, "settings", "put", "secure", key, original)
        shell("settings", "put", "secure", key, "confirmed")
        shell("wm", "fixed-to-user-rotation", "enabled")
        shell("input", "keyevent", "KEYCODE_WAKEUP")
        shell("wm", "dismiss-keyguard")
        print(adb("install", "--no-incremental", "-g", str(args.apk.resolve())), flush=True)
        undo.callback(adb, "uninstall", PACKAGE)

        # Give the home activity time to settle before changing display density.
        time.sleep(8)
        identity, evidence = None, []
        for name, w, h, density, turn in CASES:
            shell("wm", "size", f"{w}x{h}")
            shell("wm", "density", str(density))
            shell("wm", "user-rotation", "lock", str(turn))
            if identity is None:
                print(shell("am", "start", "-W", "-n", PACKAGE + "/.ApexImmersiveActivity"), flush=True)
            width, height = (h, w) if turn else (w, h)
            identity, peer = observe(name, width, height, identity)
            if not shell("wm", "density").endswith(": " + str(density)):
                raise RuntimeError(f"{name}: density change did not take effect")
            record = dict(case=name, display_px=[width, height], density_dpi=density,
                          peer_px=peer, pid=identity[0], activity=identity[1])
            evidence.append(record)
            print(record, flush=True)
            (EVIDENCE / "adaptive-window.json").write_text(json.dumps(evidence, indent=2))
        # The last step is back on the fixed 720 x 1500 cover profile.
        # Tap the visible close button, then Mixer in the bottom-left deck.
        # Keep these captures separate from the six welcome-panel probes.
        surfaces = {}

        def capture(name, width, height):
            time.sleep(1.25)
            _, peer = observe(name, width, height, identity)
            print(f"CAPTURE {name}: same live activity, JUCE peer {peer}", flush=True)
            image = (EVIDENCE / f"adaptive-{name}.png").read_bytes()
            density = int(shell("wm", "density").rsplit(":", 1)[-1])
            surfaces[name] = check_surface(name, image, width, height, density)
            (EVIDENCE / "adaptive-surfaces.json").write_text(json.dumps(surfaces, indent=2))
            return image

        shell("input", "tap", "652", "394")
        cover = capture("cover-arranger", 720, 1500)
        shell("input", "tap", "120", "1454")
        mixed = capture("cover-mixer", 720, 1500)
        if mixed == cover:
            raise RuntimeError("Mixer tap did not change the cover")
        shell("wm", "size", "1280x1792")
        shell("wm", "density", "240")
        capture("tablet-mixer", 1280, 1792)
        shell("wm", "user-rotation", "lock", "1")
        floating = capture("tablet-landscape-mixer", 1792, 1280)
        check_landscape_toolbar("tablet-landscape-mixer", floating, 1792, 240)
        shell("input", "tap", "1558", "1242")

        def exercise_tracks(name, width, height, density, image):
            initial, plus = check_landscape_toolbar(name, image, width, density)
            scale = density / 160
            if len(plus) != 1 or plus[0] >= initial:
                raise RuntimeError(f"{name}: expected a single Tracks add button before Select")
            samples = [(initial, plus)]
            for state in ("collapsed", "reopened"):
                # Anchor taps to visible controls, independent of cutout side
                # and background. The expanded header toggles left of + and
                # the collapsed 44dp header ends 8dp before Select.
                x = (plus[0] - round(52 * scale) if state == "collapsed"
                     else samples[-1][0] - round(30 * scale))
                shell("input", "tap", str(x), str(round(76 * scale)))
                frame = capture(f"{name}-tracks-{state}", width, height)
                samples.append(check_landscape_toolbar(f"{name}-{state}", frame, width, density))
            # Verify the actual tool moved, returned and left no stale '+'
            # behind. Comparing PNG bytes alone would accept blinking pixels.
            print(f"{name} Select and add glyphs (px): {samples}", flush=True)
            (start, first), (folded, hidden), (back, restored) = samples
            if (start - folded < 50 * scale or abs(back - start) > 2 * scale
                    or len(first) != 1 or first[0] >= start or hidden
                    or len(restored) != 1 or restored[0] >= back):
                raise RuntimeError(f"{name}: Tracks fold, reopen or add-button regression")

        open_tablet = capture("tablet-landscape-arranger", 1792, 1280)
        if floating == open_tablet:
            raise RuntimeError("Mixer tap did not change the tablet")
        exercise_tracks("tablet-landscape", 1792, 1280, 240, open_tablet)
        shell("wm", "user-rotation", "lock", "0")
        capture("tablet-arranger", 1280, 1792)
        shell("wm", "size", "792x1536")
        shell("wm", "density", "320")
        shell("wm", "user-rotation", "lock", "1")
        open_phone = capture("phone-landscape-arranger", 1536, 792)
        exercise_tracks("phone-landscape", 1536, 792, 320, open_phone)
        # Equal pixel dimensions with the camera on the other side. Then
        # resize the live arranger through an unfold and return to the cover.
        shell("wm", "user-rotation", "lock", "3")
        reverse = capture("phone-reverse-arranger", 1536, 792)
        check_landscape_toolbar("phone-reverse", reverse, 1536, 320)
        shell("wm", "size", "1200x1600")
        capture("unfolded-landscape-arranger", 1600, 1200)
        shell("wm", "user-rotation", "lock", "0")
        capture("unfolded-portrait-arranger", 1200, 1600)
        shell("wm", "size", "660x1200")
        capture("narrow-arranger", 660, 1200)
        shell("wm", "size", "720x1500")
        capture("cover-return-arranger", 720, 1500)
        events = adb("logcat", "-b", "events", "-d", "-s", "am_anr:I", "am_crash:I")
        if PACKAGE in events:
            raise RuntimeError("APEX ANR or crash in the Android events log")
    print("PASS: one live APEX activity across six startup sizes, four painted edges, "
          "Tracks on tablet and phone, reverse landscape, unfold and return")


if __name__ == "__main__":
    main()
