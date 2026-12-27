"""Exercise the uninstrumented Lite build on a fresh, disposable CI emulator."""
from __future__ import annotations

import argparse
import json
import os
from pathlib import Path
import subprocess
import time

import numpy as np
from PIL import Image

import test_adaptive_window as window
from run_ui_runtime_benchmark import capture_low_end_profile
from check_plugin_window import tap, find_add_button, find_close, changes

PACKAGE = "com.xziel.apex.lite"
OUT = window.EVIDENCE
shell = window.shell


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk", required=True, type=Path)
    apk = parser.parse_args().apk.resolve()
    if os.getenv("GITHUB_ACTIONS") != "true" or not any(
            shell("getprop", p) == "1" for p in ("ro.kernel.qemu", "ro.boot.qemu")):
        raise RuntimeError("Only run this on the disposable CI emulator")
    aapt = Path(os.environ["ANDROID_SDK_ROOT"]) / "build-tools/35.0.0/aapt"
    badging = subprocess.check_output([aapt, "dump", "badging", apk], text=True)
    if f"package: name='{PACKAGE}'" not in badging or "native-code: 'x86_64'" not in badging:
        raise RuntimeError("Expected the x86_64 APEX Lite APK")
    if "package:" + PACKAGE in shell("pm", "list", "packages").splitlines():
        raise RuntimeError("Refusing to replace an existing app")
    OUT.mkdir(exist_ok=True)
    capture_low_end_profile(OUT, requested_mib=4096)
    window.PACKAGE = PACKAGE
    shell("settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
    shell("settings", "put", "secure", "show_ime_with_hard_keyboard", "0")
    shell("wm", "fixed-to-user-rotation", "enabled")
    shell("input", "keyevent", "KEYCODE_WAKEUP")
    shell("wm", "dismiss-keyguard")
    print(window.adb("install", "--no-incremental", "-g", str(apk)), flush=True)
    time.sleep(8)
    report = {}
    identity = None
    screen = None

    def frame(name, delay=1.15):
        nonlocal identity
        time.sleep(delay)
        w, h, dpi = screen
        try:
            identity, peer = window.observe(name, w, h, identity)
        except subprocess.TimeoutExpired as exc:
            # Retain the exact same live Activity and repeat the read only.
            if "dumpsys" not in exc.cmd:
                raise
            identity, peer = window.observe(name, w, h, identity)
        image = np.asarray(Image.open(OUT / f"adaptive-{name}.png").convert("RGB"), dtype=np.int16)
        peak = image.max(axis=2)
        # Skip corners, camera cutouts and the outermost rounding pixel.
        # The search box can show the API 33 phone bar or tablet taskbar.
        # Only exclude an exact system strip with a visible app boundary.
        bottom = -2
        if name == "delay-only":
            (OUT / "window.txt").write_text(shell("dumpsys", "window"))
            for dp in (48, 64):
                pixels = round(dp * dpi / 160)
                last = peak[-pixels - 1, w//8:-w//8]
                bar = peak[-pixels, w//8:-w//8]
                if (bar == 0).mean() > .95 and (last >= 4).mean() >= .70:
                    bottom = -2 - pixels
                    print("IME navigation bar in pixels", pixels, flush=True)
                    break
        edges = [peak[1, w//8:-w//8], peak[bottom, w//8:-w//8],
                 peak[h//8:-h//8, 1], peak[h//8:-h//8, -2]]
        # The picker dims the full workspace, including the rightmost lane
        # (peak RGB 4 on API 33). Still reject actual black gaps and require
        # the picker itself to have opened below.
        floor = 4 if name in ("fx-picker", "delay-only") else 5
        coverage = [round(float((line >= floor).mean())*100) for line in edges]
        report[name] = dict(display=screen, peer=peer, identity=identity, edges_pct=coverage)
        print(name, report[name], flush=True)
        (OUT / "lite.json").write_text(json.dumps(report, indent=2))
        if min(coverage) < 70 or (peak > 130).sum() < 300:
            raise RuntimeError(f"Blank or incomplete surface: {name}")
        return image

    def rotate(tablet, turn):
        nonlocal screen
        w, h, dpi = (1280, 1792, 240) if tablet else (720, 1500, 320)
        if not screen or screen[2] != dpi:
            shell("wm", "size", f"{w}x{h}")
            shell("wm", "density", str(dpi))
        shell("wm", "user-rotation", "lock", str(turn))
        screen = (h, w, dpi) if turn else (w, h, dpi)
        time.sleep(1.6)
        # A density switch can race Android's rotation setting on a busy
        # emulator. Confirm the device itself turned before checking APEX.
        for attempt in range(3):
            rotations = [v.strip() for v in shell("dumpsys", "input").splitlines()
                         if "SurfaceOrientation:" in v]
            if not rotations or rotations[0].endswith(str(turn)):
                break
            shell("wm", "user-rotation", "lock", str(turn))
            time.sleep(1.6)
        if not shell("wm", "density").endswith(": " + str(dpi)):
            raise RuntimeError("Unexpected display density")

    def launch():
        print(shell("am", "start", "-W", "-n", PACKAGE + "/.ApexImmersiveActivity"), flush=True)

    rotate(True, 1)
    launch()
    frame("welcome")
    tap(190, 1100)
    frame("tablet-landscape")
    rotate(True, 0)
    frame("tablet-portrait")
    rotate(False, 0)
    phone = frame("phone-portrait")
    rotate(False, 1)
    frame("phone-landscape")
    rotate(False, 3)
    frame("phone-reverse")
    rotate(False, 0)
    frame("phone-back")
    # Measured Pixel 6 top inset and the two 44 dp phone header rows.
    tap(660, 210)
    tools = frame("tools-phone-portrait")
    tap(660, 210)
    closed_tools = frame("tools-closed")
    tap(171, 388)
    wheel = frame("track-menu-phone")
    tap(490, 1068)
    closed_wheel = frame("wheel-closed")
    if changes(closed_tools, phone).mean() > .075 or changes(closed_wheel, phone).mean() > .075:
        raise RuntimeError("Phone overlay stayed open")
    tap(120, 1454)
    mixer = frame("mixer-phone-portrait", 1.8)
    if changes(closed_wheel, mixer).mean() < .025:
        raise RuntimeError("Portrait Mixer did not open")
    rotate(False, 1)
    frame("mixer-phone-landscape")
    rotate(True, 0)
    frame("mixer-tablet-portrait")
    rotate(True, 1)
    frame("mixer-tablet-landscape")
    tap(1558, 1242)
    frame("restore")

    # Fresh launch for each overlay so a modal cannot mask a different test.
    def workspace():
        nonlocal identity
        shell("am", "force-stop", PACKAGE)
        identity = None
        launch()
        frame("reopen")
        tap(190, 1100)
        time.sleep(1)
        tap(373, 196)
        frame("track-menu-tablet")
        tap(1060, 700)
        return frame("selected")

    initial = workspace()
    tap(1736, 1242)
    sends = frame("sends-tablet-landscape")
    rotate(True, 0)
    frame("sends-tablet-portrait")
    rotate(True, 1)
    arranger = workspace()
    tap(1648, 1242)
    panel = frame("fx-rack", 1.8)
    try:
        add = find_add_button(arranger, panel)
    except RuntimeError:
        panel = frame("fx-settled", 2.5)
        add = find_add_button(arranger, panel)
    tap(*add)
    picker = frame("fx-picker")
    if changes(panel[260:510, 600:1250], picker[260:510, 600:1250]).mean() < .15:
        raise RuntimeError("Missing Add Effect sheet")
    # Reproduce the former short-window failure in Bubblegum Delay.
    tap(820, 334)
    time.sleep(.6)
    shell("input", "text", "delay")
    filtered = frame("delay-only")
    if changes(picker[450:912], filtered[450:912]).sum() < 1000:
        raise RuntimeError("Delay search did not filter the effects")
    tap(807, 474)
    editor = frame("plugin-tablet-landscape", 2.1)
    find_close(editor, panel)
    rotate(True, 0)
    frame("plugin-tablet-portrait")
    rotate(False, 0)
    frame("plugin-phone-portrait")
    rotate(False, 1)
    frame("plugin-phone-landscape")

    if PACKAGE in window.adb("logcat", "-b", "events", "-d", "-s", "am_anr:I", "am_crash:I"):
        raise RuntimeError("APEX Lite crashed or stopped responding")
    if changes(initial, sends).mean() < .012 or changes(phone, tools).mean() < .012 or changes(phone, wheel).mean() < .012:
        raise RuntimeError("Missing Sends, Tools or track overlay")
    print("PASS: Lite phone/tablet rotation, edge coverage, mixer, sends, tools and native editor")


if __name__ == "__main__":
    main()
