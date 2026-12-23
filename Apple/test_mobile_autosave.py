"""Exercise the full DAW's background save on a temporary iPhone or iPad simulator."""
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


def session(path):
    # A new launch briefly moves/replaces the lock. Do not read a stale
    # session or fail on a partial file while waiting for its successor.
    try:
        return ET.parse(path).find("SESSION")
    except (FileNotFoundError, ET.ParseError):
        return None


def new_session(path, old_id=None):
    current = session(path)
    if current is not None and current.find("PROJECT") is not None:
        identity = current.get("id")
        if identity and identity != old_id:
            return identity
    return None


def indexed(path):
    current = session(path)
    node = current.find("PROJECT") if current is not None else None
    return node.get("latestAutosave") if node is not None else None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("app")
    parser.add_argument("family", choices=["iPhone", "iPad"])
    args = parser.parse_args()
    runtimes = json.loads(sim("list", "devices", "available", "--json"))["devices"]
    runtime, model = next((runtime, d["deviceTypeIdentifier"])
                          for runtime, devices in reversed(list(runtimes.items()))
                          if ".iOS-" in runtime for d in devices if d["name"].startswith(args.family))
    # Never uninstall an existing APEX installation or erase its recovery
    # data. Run both cases on our own empty simulator and delete only that one.
    device = sim("create", "APEX-Recovery-" + args.family, model, runtime)
    try:
        sim("bootstatus", device, "-b")
        sim("install", device, args.app)
        data = Path(sim("get_app_container", device, BUNDLE, "data"))
        allow = args.family == "iPad"
        sim("privacy", device, "grant" if allow else "revoke", "microphone", BUNDLE)
        # No edit: a clean startup preview must not become recovery data.
        sim("launch", device, BUNDLE)
        lock = wait(lambda: next(data.rglob("session.lock"), None), "Startup did not create a session", 120)
        first_id = wait(lambda: new_session(lock), "Missing first session ID", 120)
        # The session index is written before the workspace is constructed.
        trace = wait(lambda: next(data.rglob("startup_trace.log"), None), "Missing startup trace", 120)
        wait(lambda: "ctor.complete" in trace.read_text(encoding="utf-8-sig"), "Startup preview not initialized", 120)
        # Allow deferred startup callbacks to run before backgrounding.
        time.sleep(5)
        sim("launch", device, "com.apple.Preferences")
        time.sleep(5)
        assert new_session(lock) == first_id and indexed(lock) == "", "Untouched template was autosaved"
        assert not any(data.rglob("*.autosave.latest.apex")), "Unexpected preview checkpoint on disk"
        sim("terminate", device, BUNDLE)
        sim("launch", device, BUNDLE)
        second_id = wait(lambda: new_session(lock, first_id), "Clean relaunch did not start a new session", 120)
        wait(lambda: trace.read_text(encoding="utf-8-sig").count("ctor.complete") >= 2,
             "Clean relaunch did not initialize the workspace", 120)
        assert indexed(lock) == "", "Clean relaunch indexed a checkpoint"
        previous = lock.with_name("session.lock.previous")
        if previous.exists():
            assert not ET.parse(previous).find("SESSION/PROJECT").get("latestAutosave"), "Clean launch indexed a fake recovery"
        print(f"PASS {args.family}: untouched startup preview, suspend and relaunch")
        sim("terminate", device, BUNDLE)
        sim("launch", device, BUNDLE, env={**os.environ, "SIMCTL_CHILD_APEX_AUTOSAVE_TEST_EDIT": "1"})
        edited_id = wait(lambda: new_session(lock, second_id), "Missing edited session ID", 120)
        wait(lambda: next(data.rglob("apex-autosave-edit-ready"), None), "APEX did not finish the track edit", 120)
        check = wait(lambda: next(data.rglob("apex-microphone-check"), None), "Audio startup timed out", 60)
        permission, inputs, outputs = check.read_text(encoding="utf-8-sig").split()
        assert permission == ("granted" if allow else "denied"), "Incorrect microphone permission"
        assert allow or int(inputs) == 0, "Microphone was denied but inputs opened"
        print(f"PASS {args.family}: microphone {permission}, {inputs} inputs, {outputs} outputs")
        assert indexed(lock) == "", "Expected the edit before the periodic autosave"
        sim("launch", device, "com.apple.Preferences")
        candidate = Path(wait(lambda: indexed(lock), "Missing background recovery file", 20))
        def verify(path):
            assert any(n.get("name") == "Autosave simulator take" for n in ET.parse(path).iter("Track"))
        verify(candidate)
        sim("terminate", device, BUNDLE)
        sim("launch", device, BUNDLE)
        wait(lambda: new_session(lock, edited_id), "Edited session did not relaunch", 120)
        wait(lambda: new_session(previous) == edited_id, "Missing previous session index for this edit", 60)
        assert ET.parse(previous).find("SESSION").get("cleanShutdown") == "0"
        assert indexed(previous) == str(candidate), "Relaunch used a stale checkpoint"
        verify(indexed(previous))
        print(f"PASS {args.family}: real project edit, background capture, process restart and indexed recovery")
    finally:
        subprocess.run(["xcrun", "simctl", "shutdown", device])
        sim("delete", device)


if __name__ == "__main__":
    main()
