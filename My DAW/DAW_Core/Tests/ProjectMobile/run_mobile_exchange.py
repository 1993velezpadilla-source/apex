"""Run the production package and document I/O on an installed mobile test app."""
import argparse
import json
from pathlib import Path
import re
import shutil
import subprocess
import time
import xml.etree.ElementTree as ET

BUNDLE = "com.xziel.apex.transferprobe"


def output(*args):
    return subprocess.check_output(args, text=True).strip()


def run(*args):
    subprocess.run(args, check=True)


def android(app, incoming, returned):
    run("adb", "install", "-r", app)
    with incoming.open("rb") as stream:
        subprocess.run(["adb", "shell", "-T", "run-as", BUNDLE, "tee", "incoming.apexzip"],
                       stdin=stream, stdout=subprocess.DEVNULL, check=True)
    run("adb", "shell", "input", "keyevent", "KEYCODE_WAKEUP")
    run("adb", "shell", "wm", "dismiss-keyguard")
    # Fresh emulators can cover the picker with the first-use fullscreen tutorial.
    run("adb", "shell", "settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
    run("adb", "shell", "monkey", "-p", BUNDLE, "1")
    for _ in range(60):
        result = subprocess.run(["adb", "shell", "run-as", BUNDLE, "cat", "result.txt"],
                                capture_output=True, text=True)
        if result.returncode == 0 and result.stdout.strip():
            if result.stdout.strip() != "PASS":
                raise RuntimeError(result.stdout)
            with returned.open("wb") as dest:
                subprocess.run(["adb", "exec-out", "run-as", BUNDLE, "cat", "returned.apexzip"],
                               stdout=dest, check=True)
            return
        # Exercise the real DocumentsUI CREATE_DOCUMENT grant, including the
        # initially empty document, then let the native code reopen it twice.
        subprocess.run(["adb", "shell", "uiautomator", "dump", "/sdcard/apex-picker.xml"],
                       capture_output=True)
        try:
            tree = ET.fromstring(output("adb", "shell", "cat", "/sdcard/apex-picker.xml"))
        except (ET.ParseError, subprocess.CalledProcessError):
            time.sleep(1)
            continue
        for node in tree.iter("node"):
            if ("documentsui" in node.get("package", "").lower() and node.get("enabled") == "true"
                    and (node.get("text", "").casefold() == "save"
                         or node.get("resource-id", "").endswith(":id/action_menu_select"))):
                x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.get("bounds")))
                run("adb", "shell", "input", "tap", str((x1+x2)//2), str((y1+y2)//2))
                break
        time.sleep(1)
    if "tree" in locals():
        labels = [(n.get("package"), n.get("resource-id"), n.get("text"))
                  for n in tree.iter("node") if n.get("text") or n.get("clickable") == "true"]
        print("Visible controls on the test emulator:", labels)
    subprocess.run(["adb", "logcat", "-d", "-s", "AndroidRuntime:E", "ActivityTaskManager:I"], check=False)
    raise RuntimeError("DocumentsUI transfer timed out")


def apple(family, app, incoming, returned):
    devices = json.loads(output("xcrun", "simctl", "list", "-j", "devices", "available"))["devices"]
    candidates = [d for runtime, ds in devices.items() if ".iOS-" in runtime for d in ds
                  if d["name"].startswith(family)]
    if not candidates:
        raise RuntimeError("No available " + family + " simulator")
    device = candidates[-1]
    uid = device["udid"]
    if device["state"] != "Booted":
        run("xcrun", "simctl", "boot", uid)
    try:
        run("xcrun", "simctl", "bootstatus", uid, "-b")
        run("xcrun", "simctl", "install", uid, app)
        folder = Path(output("xcrun", "simctl", "get_app_container", uid, BUNDLE, "data")) / "Documents"
        shutil.copyfile(incoming, folder / "incoming.apexzip")
        run("xcrun", "simctl", "launch", uid, BUNDLE)
        result = folder / "result.txt"
        for _ in range(90):
            if result.exists() and result.stat().st_size:
                if result.read_text(encoding="utf-8-sig").strip() != "PASS":
                    raise RuntimeError(result.read_text())
                shutil.copyfile(folder / "returned.apexzip", returned)
                return
            time.sleep(1)
        raise RuntimeError(f"{family} transfer timed out")
    finally:
        run("xcrun", "simctl", "shutdown", uid)


if __name__ == "__main__":
    parser = argparse.ArgumentParser()
    parser.add_argument("platform", choices=["Android", "iPhone", "iPad"])
    for arg in ("app", "incoming", "returned"):
        parser.add_argument(arg, type=Path)
    args = parser.parse_args()
    if args.platform == "Android":
        android(args.app, args.incoming, args.returned)
    else:
        apple(args.platform, args.app, args.incoming, args.returned)
    print("PASS", args.platform, "opened Windows package, saved, overwrote, reopened and returned package")
