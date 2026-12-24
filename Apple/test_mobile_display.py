"""Run the signed simulator app on fresh phone and tablet simulators.

Use --device to drive the installed application with XCTest on a clean
simulator. This also works when JUCE hosts a legacy window with no scene.
The in-app scene probe remains available separately for scene-based builds.
All view frames below are in screen points, all screenshots in native pixels.
"""
import argparse
import json
import os
from pathlib import Path
import plistlib
import shutil
import struct
import subprocess
import time

from test_mobile_autosave import sim, wait


# Prefer the two 2022 M2 profiles and a compact home-button phone. Each list
# also covers newer runtimes with a smaller selection of supported devices.
PROFILES = {
    "phones": {
        "compact": ["iPhone SE (3rd generation)", "iPhone 13 mini", "iPhone 12 mini",
                    "iPhone 16e", "iPhone 15"],
        "regular": ["iPhone 16", "iPhone 15 Pro", "iPhone 17", "iPhone 14", "iPhone 16 Pro"],
        "max": ["iPhone 16 Pro Max", "iPhone 17 Pro Max", "iPhone 15 Pro Max", "iPhone 14 Pro Max"],
    },
    "tablets": {
        "mini": ["iPad mini (A17 Pro)", "iPad mini (6th generation)", "iPad (10th generation)"],
        "pro11": ["iPad Pro (11-inch) (4th generation)", "iPad Pro 11-inch (M4)",
                  "iPad Pro 11-inch (M5)", "iPad Air 11-inch (M2)"],
        "pro13": ["iPad Pro (12.9-inch) (6th generation)", "iPad Pro 13-inch (M4)",
                  "iPad Pro 13-inch (M5)", "iPad Air 13-inch (M2)"],
    },
}
STAGES = ("portrait-arranger", "portrait-mixer", "landscape-mixer",
          "landscape-arranger", "landscape-tracks-collapsed", "landscape-tracks-reopened",
          "landscape-audio", "portrait-audio", "portrait-return")


EXIT_STAGES = tuple(f"{step}-{action}" for action in ("cancel", "discard")
                    for step in ("project-before", "exit-before", "exit-after"))
CAPTURES = (*STAGES, "portrait-startup", "landscape-dismissed", *EXIT_STAGES)


def devices():
    inventory = json.loads(sim("list", "--json", timeout=60))
    kinds = {d["name"]: d["identifier"] for d in inventory["devicetypes"]}
    runtimes = []
    for runtime in inventory["runtimes"]:
        if ".iOS-" not in runtime["identifier"] or not runtime.get("isAvailable", False):
            continue
        version = tuple(int(x) for x in runtime["version"].split("."))
        if version[0] >= 16:
            runtimes.append((version, runtime["identifier"]))
    if not runtimes:
        raise RuntimeError("No available iOS 16+ simulator runtime")
    return kinds, [ident for _, ident in sorted(runtimes, reverse=True)]


def create(profile, models, kinds, runtimes):
    for model in models:
        if model not in kinds:
            continue
        for runtime in runtimes:
            try:
                udid = sim("create", "APEX-" + profile, kinds[model], runtime, timeout=60)
                return udid, model, runtime
            except subprocess.CalledProcessError:
                continue
    raise RuntimeError(f"No usable simulator for {profile}: {models}")


def boot_simulator(udid):
    # Timeout kills the observer, not the in-progress first boot. Give that
    # same disposable simulator one final wait before installing anything.
    try:
        sim("bootstatus", udid, "-b", timeout=480)
    except subprocess.TimeoutExpired:
        print("Waiting for slow simulator startup on", udid, flush=True)
        sim("bootstatus", udid, "-b", timeout=300)


def check_frame(label, outer, inner, tolerance=1):
    if len(inner) != 4:
        raise ValueError(f"{label} is not showing")
    x, y, w, h = inner
    left, top, width, height = outer
    if (w <= 0 or h <= 0 or x < left - tolerance or y < top - tolerance
            or x + w > left + width + tolerance or y + h > top + height + tolerance):
        raise ValueError(f"{label} {inner} is empty or clipped by {outer}")


def validate(stage, frame, png):
    name = STAGES[stage]
    _, _, w, h = frame["window"]
    if frame["stage"] != stage or (w < h) != name.startswith("portrait"):
        raise ValueError(f"{name} wrong orientation or stage: {frame}")
    left, top, right, bottom = frame["safe"]
    landscape = name.startswith("landscape")
    content = frame["content"]
    # The visual deck reaches the physical bottom. The header and floating
    # panels stay safe. In landscape the leading camera margin is inside Tracks.
    check_frame("content", frame["window"], content)
    if not frame["statusHidden"]:
        raise ValueError(f"{name} status bar still visible")
    x, y, width, height = content
    if (abs(x - (0 if landscape else left)) > 1 or abs(y - top) > 1
            or abs(y + height - h) > 1 or abs(x + width - (w - right)) > 1):
        raise ValueError(f"{name} unexpected full-screen bounds: {frame}")
    safe = [left, top, w - left - right, h - top - bottom]
    for part in ("menu", "tracks", "transport"):
        check_frame(part, content, frame[part])
    menu, tracks, timeline, bar = [frame[k] for k in ("menu", "tracks", "timeline", "transport")]
    check_frame("menu", safe, menu)
    if abs(tracks[0] - x) > 1 or abs(bar[1] + bar[3] - h) > 1:
        raise ValueError(f"{name} inset Tracks or transport: {frame}")
    if name == "portrait-mixer":
        # quickMixTrackWidth() gives the untouched portrait mixer the entire
        # workspace. The timeline must collapse exactly at its right edge.
        x, y, width, height = tracks
        if (x != frame["content"][0] or width != frame["content"][2]
                or timeline != [x + width, y, 0, height]):
            raise ValueError(f"{name} did not replace the timeline: {frame}")
    else:
        check_frame("timeline", frame["content"], timeline)
    if (tracks[0] + tracks[2] > timeline[0] or menu[1] + menu[3] > min(tracks[1], timeline[1])
            or max(tracks[1] + tracks[3], timeline[1] + timeline[3]) > bar[1]):
        raise ValueError(f"{name} overlapping menu, tracks, timeline or transport: {frame}")
    if frame["inline"] != (name == "portrait-mixer"):
        raise ValueError(f"{name} unexpected inline mixer")
    if 3 <= stage <= 5:
        folded = stage == 4
        if frame["folded"] != folded or frame["trackAdd"] == folded or frame["toolbarAdd"]:
            raise ValueError(f"{name} unexpected Tracks or duplicate add button: {frame}")
        toolbar = frame["toolbar"]
        check_frame("toolbar", timeline, toolbar)
        if frame["content"][2] >= 440 and frame["content"][3] >= 204:
            # Wide mobile header. Undo/redo require 84 points and the eye
            # and lock each require 36 with at least 4 points between them.
            reserve = timeline[0] + timeline[2] - toolbar[0] - toolbar[2]
            if reserve < 84 + 36 + 4 + 36:
                raise ValueError(f"{name} only {reserve} points after toolbar: {frame}")
    if name == "landscape-mixer":
        check_frame("floating mixer", safe, frame["mixer"])
    elif frame["mixer"]:
        raise ValueError(f"{name} unexpected floating mixer")
    if name.endswith("-audio"):
        check_frame("audio settings", safe, frame["audio"])
    elif frame["audio"]:
        raise ValueError(f"{name} unexpected audio settings")
    with png.open("rb") as handle:
        header = handle.read(24)
    if not header.startswith(b"\x89PNG\r\n\x1a\n") or png.stat().st_size < 16384:
        raise ValueError(f"Missing or implausible screenshot {png}")
    px, py = struct.unpack(">II", header[16:24])
    if px < w or py < h or abs(px / w - py / h) > 0.01:
        raise ValueError(f"Screenshot {px}x{py} does not match window {w}x{h}")


def validate_tracks(frames):
    before, folded, restored = frames[3:6]
    for key in ("tracks", "timeline", "toolbar"):
        if restored[key] != before[key]:
            raise ValueError(f"{key} failed to return after reopening Tracks")
    gain = before["tracks"][2] - folded["tracks"][2]
    if gain <= 0 or abs(folded["tracks"][2] - folded["safe"][0] - 44) > 1:
        raise ValueError(f"Tracks did not retain 44 usable points: {folded}")
    for key in ("timeline", "toolbar"):
        x, y, width, height = before[key]
        new_x, new_y, new_width, new_height = folded[key]
        if (abs(new_x - (x - gain)) > 1 or abs(new_width - (width + gain)) > 1
                or (new_y, new_height) != (y, height)):
            raise ValueError(f"{key} did not reclaim the {gain} points from Tracks: {folded}")


def external(app, bundle, output, profile, models, inventory):
    udid, model, runtime = create(profile, models, *inventory)
    dest = output / profile
    dest.mkdir(parents=True, exist_ok=True)
    (dest / "model.txt").write_text(f"{model}\n{runtime}\n")
    print("BOOT", profile, model, runtime, flush=True)
    project = Path(__file__).with_name("RotationDriver.xcodeproj")
    result = dest.resolve().parent.parent / f"{profile}.xcresult"
    command = ["xcodebuild", "test", "-project", str(project), "-scheme", "RotationDriver",
               "-destination", f"platform=iOS Simulator,id={udid}", "-parallel-testing-enabled", "NO",
               "-resultBundlePath", str(result), "COMPILER_INDEX_STORE_ENABLE=NO"]
    try:
        boot_simulator(udid)
        # Cold simulator registration can stall after boot. Retry only
        # timeouts during setup, never a failed test or assertion.
        for args in (("install", str(app)), ("privacy", "grant", "microphone", bundle),
                     ("launch", bundle)):
            print("Preparing simulator", args[0], flush=True)
            try:
                sim(args[0], udid, *args[1:], timeout=360)
            except subprocess.TimeoutExpired:
                print("Retrying simulator setup", args[0], flush=True)
                sim(args[0], udid, *args[1:], timeout=360)
        app_data = Path(sim("get_app_container", udid, bundle, "data", timeout=60))
        for stale in app_data.rglob("apex-exit-complete"):
            stale.unlink()
        time.sleep(12)
        with (dest / "rotation.log").open("w") as log:
            result_code = subprocess.run(command, stdout=log, stderr=subprocess.STDOUT,
                                         timeout=1000).returncode
        print((dest / "rotation.log").read_text()[-4500:], flush=True)
        try:
            container = sim("get_app_container", udid, "com.xziel.rotationdriver.xctrunner", "data",
                            timeout=60)
            for name in CAPTURES:
                for ext in (".png", ".json"):
                    source = Path(container) / "tmp" / (name + ext)
                    if source.is_file():
                        shutil.copyfile(source, dest / source.name)
        except subprocess.CalledProcessError:
            pass
        # XCTest may clean up the runner's temporary container. Keep copies
        # of the actual UI attachments so the source of every PNG is auditable.
        if not all((dest / (name + ".png")).is_file() for name in (*STAGES, *EXIT_STAGES)):
            exported = result.with_suffix(".attachments")
            subprocess.run(["xcrun", "xcresulttool", "export", "attachments", "--path", str(result),
                            "--output-path", str(exported)], check=True, timeout=120)
            manifest = exported / "manifest.json"
            shutil.copyfile(manifest, dest / "attachment-manifest.json")
            for batch in json.loads(manifest.read_text()):
                for att in batch.get("attachments", []):
                    title = att["suggestedHumanReadableName"]
                    for name in CAPTURES:
                        if title.startswith(name):
                            source = exported / att["exportedFileName"]
                            if source.read_bytes()[:8] == b"\x89PNG\r\n\x1a\n":
                                shutil.copyfile(source, dest / (name + ".png"))
        if result_code:
            raise RuntimeError("XCTest failed. Inspect rotation.log")
        marker = next(app_data.rglob("apex-exit-complete"), None)
        if marker is None or marker.read_text(encoding="utf-8-sig") != "shutdown complete":
            raise RuntimeError("APEX did not finish shutting down after confirmed Exit")
        shutil.copyfile(marker, dest / "clean-exit.txt")
        print("PASS", model, "Exit cancelled, confirmed, shut down and relaunched", flush=True)
        for name in STAGES:
            path = dest / (name + ".png")
            with path.open("rb") as f:
                hdr = f.read(24)
            w,h = struct.unpack(">II",hdr[16:24])
            if path.stat().st_size < 16000 or (w<h) != name.startswith("portrait"):
                raise ValueError(f"Incorrect screenshot for {name} at {w}x{h}")
            print("CAPTURE", model, name, w, h, flush=True)
        for original, changed in [(0,1),(2,3),(3,4),(4,5),(7,8)]:
            if (dest/(STAGES[original]+".png")).read_bytes() == (dest/(STAGES[changed]+".png")).read_bytes():
                raise ValueError("No visible change for " + STAGES[changed])
        if 'Captured landscape-dismissed' in (dest / 'rotation.log').read_text():
            after = dest / 'landscape-dismissed.png'
            if (not after.is_file() or after.read_bytes() == (dest / 'landscape-audio.png').read_bytes()):
                raise ValueError("Closing the rotated audio device panel did not change the screen")
        return {"model":model,"runtime":runtime,"stages":list(STAGES)}
    except Exception:
        subprocess.run(["xcrun","simctl","io",udid,"screenshot", str(dest/"failure.png")],timeout=90)
        raise
    finally:
        for action in ("shutdown","delete"):
            subprocess.run(["xcrun","simctl",action,udid],timeout=120)


def run(app, bundle, output, profile, models, inventory):
    udid, model, runtime = create(profile, models, *inventory)
    dest = output / profile
    dest.mkdir(parents=True, exist_ok=True)
    print(f"BOOT {profile}: {model}, {runtime}", flush=True)
    temp = None
    try:
        boot_simulator(udid)
        sim("install", udid, str(app), timeout=180)
        sim("privacy", udid, "grant", "microphone", bundle, timeout=60)
        temp = Path(sim("get_app_container", udid, bundle, "data", timeout=90)) / "tmp"
        sim("launch", udid, bundle, timeout=180,
            env={**os.environ, "SIMCTL_CHILD_APEX_DISPLAY_TEST": "1"})

        def finished():
            error = temp / "apex-display-error"
            if error.exists():
                raise RuntimeError(error.read_text())
            return (temp / f"apex-display-{len(STAGES) - 1}.json").is_file()

        wait(finished, f"Timed out waiting for APEX display stages on {model}", 150)
        frames = []
        for i, stage in enumerate(STAGES):
            frame = json.loads((temp / f"apex-display-{i}.json").read_text())
            validate(i, frame, temp / f"apex-display-{i}.png")
            print(f"PASS {model} {stage}: {frame}", flush=True)
            frames.append(frame)
        validate_tracks(frames)
        if frames[0]["content"] != frames[-1]["content"] or frames[0]["timeline"] != frames[-1]["timeline"]:
            raise ValueError(f"{model} failed to restore the original portrait layout")
        return {"model": model, "runtime": runtime, "frames": frames}
    except Exception:
        subprocess.run(["xcrun", "simctl", "io", udid, "screenshot", str(dest / "failure.png")],
                       check=False, timeout=30)
        raise
    finally:
        try:
            (dest / "model.txt").write_text(f"{model}\n{runtime}\n")
            if temp is not None:
                for i, stage in enumerate(STAGES):
                    for ext in ("png", "json"):
                        source = temp / f"apex-display-{i}.{ext}"
                        if source.is_file():
                            shutil.copy2(source, dest / f"{stage}.{ext}")
        finally:
            # Only these disposable simulators, never the developer's devices.
            for action in ("shutdown", "delete"):
                subprocess.run(["xcrun", "simctl", action, udid], check=False, timeout=60)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("app", type=Path)
    parser.add_argument("--device")
    parser.add_argument("--group", choices=["all", *PROFILES], default="all")
    parser.add_argument("--output", type=Path, default=Path("display"))
    args = parser.parse_args()
    args.output.mkdir(parents=True, exist_ok=True)
    bundle = plistlib.loads((args.app / "Info.plist").read_bytes())["CFBundleIdentifier"]
    inventory = devices()
    summary, failures = {}, {}
    if args.device:
        options = {k:v for group in PROFILES.values() for k,v in group.items()}
        external(args.app.resolve(), bundle, args.output, args.device, options[args.device], inventory)
        return
    for group, profiles in PROFILES.items():
        if args.group not in ("all", group):
            continue
        for profile, models in profiles.items():
            started = time.monotonic()
            try:
                summary[profile] = run(args.app.resolve(), bundle, args.output, profile, models, inventory)
            except Exception as exc:
                failures[profile] = str(exc)
                print(f"FAIL {profile}: {exc}", flush=True)
            print(f"{profile} took {time.monotonic() - started:.1f}s", flush=True)
    (args.output / "summary.json").write_text(
        json.dumps({"passed": summary, "failed": failures}, indent=2) + "\n")
    if failures:
        raise SystemExit(f"Display checks failed: {failures}")


if __name__ == "__main__":
    main()
