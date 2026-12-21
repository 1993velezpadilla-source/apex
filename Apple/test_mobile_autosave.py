"""Exercise the full DAW's background save on a booted iPhone or iPad simulator."""
import argparse
import json
import os
from pathlib import Path
import subprocess
import time
import xml.etree.ElementTree as ET

BUNDLE = "com.xziel.apex"


def sim(*args, **kwargs):
    return subprocess.check_output(["xcrun", "simctl", *args], text=True, **kwargs).strip()


def wait(check, message, seconds):
    end = time.monotonic() + seconds
    while time.monotonic() < end:
        result = check()
        if result:
            return result
        time.sleep(0.25)
    raise RuntimeError(message)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("app")
    parser.add_argument("family", choices=["iPhone", "iPad"])
    args = parser.parse_args()
    runtimes = json.loads(sim("list", "devices", "available", "--json"))["devices"]
    device = next(d["udid"] for runtime, devices in reversed(list(runtimes.items()))
                  if ".iOS-" in runtime for d in devices if d["name"].startswith(args.family))
    sim("bootstatus", device, "-b")
    try:
        sim("install", device, args.app)
        data = Path(sim("get_app_container", device, BUNDLE, "data"))
        allow = args.family == "iPad"
        sim("privacy", device, "grant" if allow else "revoke", "microphone", BUNDLE)
        for old in data.rglob("apex-microphone-check"):
            old.unlink()
        sim("launch", device, BUNDLE, env={**os.environ, "SIMCTL_CHILD_APEX_AUTOSAVE_TEST_EDIT": "1"})
        wait(lambda: next(data.rglob("apex-autosave-edit-ready"), None), "APEX did not finish the track edit", 120)
        check = wait(lambda: next(data.rglob("apex-microphone-check"), None), "Audio startup timed out", 60)
        permission, inputs, outputs = check.read_text(encoding="utf-8-sig").split()
        assert permission == ("granted" if allow else "denied"), "Incorrect microphone permission"
        assert allow or int(inputs) == 0, "Microphone was denied but inputs opened"
        print(f"PASS {args.family}: microphone {permission}, {inputs} inputs, {outputs} outputs")
        lock = next(data.rglob("session.lock"))
        def indexed(path):
            node = ET.parse(path).find("SESSION/PROJECT")
            return node.get("latestAutosave") if node is not None else None
        assert not indexed(lock), "Expected the edit before the periodic autosave"
        sim("launch", device, "com.apple.Preferences")
        candidate = Path(wait(lambda: indexed(lock), "Missing background recovery file", 20))
        def verify(path):
            assert any(n.get("name") == "Autosave simulator take" for n in ET.parse(path).iter("Track"))
        verify(candidate)
        sim("terminate", device, BUNDLE)
        sim("launch", device, BUNDLE)
        previous = lock.with_name("session.lock.previous")
        wait(previous.is_file, "Missing previous session index", 60)
        assert ET.parse(previous).find("SESSION").get("cleanShutdown") == "0"
        verify(indexed(previous))
        print(f"PASS {args.family}: real project edit, background capture, process restart and indexed recovery")
    finally:
        sim("shutdown", device)


if __name__ == "__main__":
    main()
