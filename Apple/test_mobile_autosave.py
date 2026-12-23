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
        # No edit: a clean startup preview must not become recovery data.
        # This test has a dedicated simulator; prior cases can leave a
        # deliberately recoverable checkpoint, so start with a fresh app.
        sim("uninstall", device, BUNDLE)
        sim("install", device, args.app)
        data = Path(sim("get_app_container", device, BUNDLE, "data"))
        sim("privacy", device, "grant" if allow else "revoke", "microphone", BUNDLE)
        sim("launch", device, BUNDLE)
        lock = wait(lambda: next(data.rglob("session.lock"), None), "Startup did not create a session", 120)
        # The session index is written before the workspace is constructed.
        trace = wait(lambda: next(data.rglob("startup_trace.log"), None), "Missing startup trace", 120)
        wait(lambda: "ctor.complete" in trace.read_text(encoding="utf-8-sig"), "Startup preview not initialized", 120)
        # Allow deferred startup callbacks to run before backgrounding.
        time.sleep(5)
        sim("launch", device, "com.apple.Preferences")
        time.sleep(5)
        assert not ET.parse(lock).find("SESSION/PROJECT").get("latestAutosave"), "Untouched template was autosaved"
        sim("terminate", device, BUNDLE)
        sim("launch", device, BUNDLE)
        time.sleep(5)
        previous = lock.with_name("session.lock.previous")
        if previous.exists():
            assert not ET.parse(previous).find("SESSION/PROJECT").get("latestAutosave"), "Clean launch indexed a fake recovery"
        print(f"PASS {args.family}: untouched startup preview, suspend and relaunch")
        sim("terminate", device, BUNDLE)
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
