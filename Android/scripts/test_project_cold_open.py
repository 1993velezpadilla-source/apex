"""Open full six-source projects via Android DocumentsUI after process death."""
import argparse
import io
import os
from pathlib import Path
import re
import struct
import subprocess
import tempfile
import time
import xml.etree.ElementTree as ET
import zipfile


def adb(*args, binary=False):
    data = subprocess.check_output(["adb", *args], timeout=45)
    return data if binary else data.decode(errors="replace").strip()


def screenshot(path):
    data = adb("exec-out", "screencap", "-p", binary=True)
    path.write_bytes(data)
    return struct.unpack(">II", data[16:24])


def wait(check, seconds, description):
    deadline = time.monotonic() + seconds
    while time.monotonic() < deadline:
        result = check()
        if result:
            return result
        time.sleep(0.25)
    raise RuntimeError("Timed out waiting for " + description)


def nodes():
    adb("shell", "uiautomator", "dump", "/data/local/tmp/apex-cold-window.xml")
    try:
        return list(ET.fromstring(adb("shell", "cat", "/data/local/tmp/apex-cold-window.xml")).iter("node"))
    except ET.ParseError:
        return []


def tap_node(rows, label):
    for node in rows:
        fields = [node.get(key, "").casefold() for key in ("text", "content-desc", "resource-id")]
        if label.casefold() in fields:
            x1, y1, x2, y2 = map(int, re.findall(r"\d+", node.get("bounds")))
            adb("shell", "input", "tap", str((x1+x2)//2), str((y1+y2)//2))
            return True
    return False


def make_inputs(folder, package):
    state = ET.Element("DAWProject", version="10", name="Cold session", projectSampleRate="48000")
    tracks = ET.SubElement(state, "Tracks")
    for i in range(10):
        ET.SubElement(tracks, "Track", id=f"TRK_{i+1}", name=f"Track {i+1}")
    ET.SubElement(ET.SubElement(tracks, "MasterTrack"), "Track", id="MASTER", name="Master")
    clips = ET.SubElement(state, "Clips")
    manifest = ET.Element("APEXPackage", version="1")
    # Match files created by APEX imports. Files pushed under Android/data
    # by the shell may be hidden from a scoped-storage application.
    app_home = f"/data/user/0/{package}"
    media = app_home + "/files/APEX/ImportedAudio/cold-media"
    uid = adb("shell", "stat", "-c", "%u", app_home)
    adb("shell", "mkdir", "-p", media)
    with zipfile.ZipFile(folder/"ColdTransfer.apexzip", "w") as archive:
        for i in range(6):
            name = f"tone-{i}." + ("mp3" if i < 2 else "m4a")
            file = folder/name
            subprocess.run(["ffmpeg", "-loglevel", "error", "-f", "lavfi", "-i",
                            f"sine=frequency={180+i*40}:sample_rate=48000:duration=128",
                            "-ac", "1", "-b:a", "64k", str(file)], check=True)
            adb("push", str(file), media+"/"+name)
            path = f"Media/{i}/{name}"
            ET.SubElement(clips, "AudioClip", id=f"CLP_{i+1}", trackID=f"TRK_{i+1}",
                          name=name, sourceFile=media+"/"+name, type="0",
                          startPosition="0", length=str(128*48000))
            checksum = 14695981039346656037
            for b in file.read_bytes():
                checksum = ((checksum ^ b) * 1099511628211) & 0xffffffffffffffff
            ET.SubElement(manifest, "Asset", path=path, size=str(file.stat().st_size),
                          checksum=f"{checksum:x}")
            archive.write(file, path)
        ET.ElementTree(state).write(folder/"ColdSession", encoding="utf-8")
        for i, clip in enumerate(clips):
            clip.set("sourceFile", f"Media/{i}/{clip.get('name')}")
        archive.writestr("project.dawproj", ET.tostring(state))
        archive.writestr("manifest.xml", ET.tostring(manifest))
    adb("shell", "chown", "-R", f"{uid}:{uid}", app_home+"/files/APEX")
    adb("shell", "restorecon", "-RF", app_home+"/files/APEX")
    (folder/"Vocal.apex").write_bytes((folder/"ColdTransfer.apexzip").read_bytes())
    for name in ("ColdSession", "ColdTransfer.apexzip", "Vocal.apex"):
        adb("push", str(folder/name), "/sdcard/Download/"+name)
        adb("shell", "am", "broadcast", "-a", "android.intent.action.MEDIA_SCANNER_SCAN_FILE",
            "-d", "file:///sdcard/Download/"+name)


def choose(name, evidence):
    # Android accessibility exposes the transparent JUCE Open Project button.
    # Some emulator images only expose the custom canvas. Its middle action
    # is Open Project on the portrait startup panel.
    def open_picker():
        row = nodes()
        if any("documentsui" in node.get("package", "").lower() for node in row):
            return True
        # Open Project now opens the local project catalog. Browse Files
        # enters the OS picker, even when the local catalog is empty.
        if (tap_node(row, "Discard Recovery") or tap_node(row, "Browse Files")
                or tap_node(row, "Open Project")):
            return False
        w, h = screenshot(evidence/"startup.png")
        adb("shell", "input", "tap", str(w//2), str(int(h*.54)))
        return False
    wait(open_picker, 65, "real document picker")
    def navigate():
        if "preparing sources=6" in projectlog():
            return True
        row = nodes()
        if not any("documentsui" in n.get("package", "").lower() for n in row):
            return False
        # The drawer can expose the filename behind it via accessibility.
        # Select an actual folder and confirm dispatch, not just a tap.
        if any("roots_list" in n.get("resource-id", "") or
               n.get("content-desc") == "Hide roots" for n in row):
            if not tap_node(row, "Downloads"):
                adb("shell", "input", "keyevent", "KEYCODE_BACK")
        elif tap_node(row, name):
            print("Tapped", name, "waiting for APEX to confirm", flush=True)
        elif not tap_node(row, "Download") and not tap_node(row, "Downloads"):
            tap_node(row, "Show roots") or tap_node(row, "Show navigation drawer")
        time.sleep(1)
        return False
    wait(navigate, 105, "APEX media preparation for " + name)


def projectlog():
    return adb("logcat", "-d", "-s", "APEX_PROJECT_OPEN:I")


def check_cold_intro(evidence):
    # Use the app's own launch and mount timestamps. A slow adb connection
    # must not make the former 125 ms Lite splash pass for the full movie.
    def event_time(marker):
        log = adb("logcat", "-d", "-v", "epoch", "-s", "APEX_ANDROID_BOOT:I")
        for line in log.splitlines():
            if marker in line:
                return float(line.split()[0])
        return None

    start = wait(lambda: event_time("02 creating fast first-paint"), 45, "native launch")
    time.sleep(2.6)
    screenshot(evidence / "boot-portrait.png")
    end = wait(lambda: event_time("mounted window="), 60, "editor after intro")
    elapsed = end - start
    if elapsed < 4.4:
        raise RuntimeError(f"APEX cut the 4.5 s intro short ({elapsed:.3f} s)")
    print(f"PASS Android: editor mounted {elapsed:.3f} s after native window startup", flush=True)


def exercise(package, name, evidence):
    adb("shell", "am", "force-stop", package)
    adb("shell", "wm", "user-rotation", "lock", "0")
    adb("logcat", "-c")
    adb("shell", "monkey", "-p", package, "1")
    if name == "ColdTransfer.apexzip":
        check_cold_intro(evidence)
    else:
        time.sleep(4)
    choose(name, evidence)
    wait(lambda: "preparing sources=6" in projectlog(), 45, "native media preparation")
    screenshot(evidence/(name+"-portrait.png"))
    adb("shell", "wm", "user-rotation", "lock", "1")
    def landscape():
        # WindowManager can rotate the display one frame before JUCE relayout.
        # In that frame the right half remains pure black. Sample the app area
        # away from Android's bars to confirm the landscape surface was painted.
        frame = adb("exec-out", "screencap", binary=True)
        w, h, _ = struct.unpack_from("<III", frame)
        if w <= h:
            return False
        offset = len(frame) - 4*w*h
        if offset not in (12, 16):
            raise RuntimeError("Unexpected raw screencap format")
        samples = [offset + 4*(y*w+x) for x in range(3*w//4, 9*w//10, 24)
                   for y in range(h//4, 3*h//4, 24)]
        return sum(any(frame[i:i+3]) for i in samples) > 0.9*len(samples)
    rotated_at = time.monotonic()
    wait(landscape, 35, "APEX repainting the full landscape surface")
    print(f"{name}: full landscape repaint observed in {time.monotonic()-rotated_at:.2f}s", flush=True)
    screenshot(evidence/(name+"-landscape.png"))
    wait(lambda: "restore=ready tracks=10 clips=6 decoded=6" in projectlog(),
         480, "all six decoded audio sources and the live project")
    screenshot(evidence/(name+"-ready.png"))
    # The ready log precedes the final UI frame and overlay dismissal.
    time.sleep(1.5)
    if package in adb("logcat", "-b", "events", "-d", "-s", "am_anr:I"):
        raise RuntimeError("APEX ANR")
    print(projectlog(), flush=True)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--apk", type=Path, required=True)
    args = parser.parse_args()
    if adb("shell", "getprop", "ro.kernel.qemu") != "1" and adb("shell", "getprop", "ro.boot.qemu") != "1":
        raise RuntimeError("This check requires an emulator.")
    evidence = Path("android-ui-runtime-evidence")
    evidence.mkdir(exist_ok=True)
    aapt = Path(os.environ["ANDROID_HOME"])/"build-tools/35.0.0/aapt"
    badging = subprocess.check_output([aapt, "dump", "badging", args.apk], text=True)
    package = re.search(r"package: name='([^']+)'", badging)[1]
    adb("root")
    adb("wait-for-device")
    if adb("shell", "id", "-u") != "0":
        raise RuntimeError("API test image must support app-private media fixtures")
    # The disposable Pixel image can display a Launcher ANR above DocumentsUI
    # during cold boot. The home screen is outside this test. APEX and the
    # system picker retain normal input dispatching and ANR reporting.
    packages = adb("shell", "pm", "list", "packages").splitlines()
    for launcher in ("com.google.android.apps.nexuslauncher", "com.android.launcher3"):
        if "package:" + launcher in packages:
            adb("shell", "am", "force-stop", launcher)
            adb("shell", "pm", "disable-user", "--user", "0", launcher)
    adb("install", "-g", str(args.apk))
    adb("shell", "input", "keyevent", "KEYCODE_WAKEUP")
    adb("shell", "wm", "size", "720x1600")
    adb("shell", "wm", "density", "280")
    adb("shell", "wm", "dismiss-keyguard")
    adb("shell", "settings", "put", "secure", "immersive_mode_confirmations", "confirmed")
    adb("shell", "wm", "fixed-to-user-rotation", "enabled")
    try:
        with tempfile.TemporaryDirectory() as temporary:
            make_inputs(Path(temporary), package)
            exercise(package, "ColdTransfer.apexzip", evidence)
            exercise(package, "ColdSession", evidence)
            exercise(package, "Vocal.apex", evidence)
            # Save through APEX's normal shortcut into the selected content URI.
            # Check for serialized state absent from the input before stopping it.
            adb("shell", "input", "keycombination", "KEYCODE_CTRL_LEFT", "KEYCODE_S")
            def saved():
                source = adb("exec-out", "cat", "/sdcard/Download/Vocal.apex", binary=True)
                try:
                    with zipfile.ZipFile(io.BytesIO(source)) as package_file:
                        root = ET.fromstring(package_file.read("project.dawproj"))
                        assets = ET.fromstring(package_file.read("manifest.xml"))
                        if len(assets) != 6 or package_file.testzip() is not None:
                            return False
                        if any(clip.get("sourceFile") not in package_file.namelist()
                               for clip in root.findall("./Clips/AudioClip")):
                            return False
                except (ET.ParseError, KeyError, zipfile.BadZipFile, EOFError):
                    return False
                return root.get("savedAt") and len(root.findall("./Clips/AudioClip")) == 6
            wait(saved, 40, "real Save through the Android document provider")
            time.sleep(1.5)
            screenshot(evidence/"project-saved.png")
            # A fresh sandbox after a device update must not need any old
            # recordings, extracted audio or private document mirror.
            adb("shell", "am", "force-stop", package)
            assert "Success" in adb("shell", "pm", "clear", package)
            adb("shell", "pm", "grant", package, "android.permission.RECORD_AUDIO")
            exercise(package, "Vocal.apex", evidence)
            original = adb("exec-out", "cat", "/sdcard/Download/Vocal.apex", binary=True)
            # Add a track through the production command, then leave for Settings.
            adb("shell", "input", "keycombination", "KEYCODE_CTRL_LEFT", "KEYCODE_T")
            adb("shell", "am", "start", "-a", "android.settings.SETTINGS")
            lock = adb("shell", "find", "/data/user/0/" + package, "-name", "session.lock").splitlines()[0]
            def checkpoint():
                project = ET.fromstring(adb("exec-out", "cat", lock, binary=True)).find("SESSION/PROJECT")
                saved = project.get("latestAutosave") if project is not None else ""
                if not saved:
                    return False
                xml = ET.fromstring(adb("exec-out", "cat", saved, binary=True))
                return len(xml.findall("./Tracks/Track")) == 11 and len(xml.findall("./Clips/AudioClip")) == 6
            wait(checkpoint, 20, "the unsaved 11th track and six clips in the background checkpoint")
            assert original == adb("exec-out", "cat", "/sdcard/Download/Vocal.apex", binary=True)
            adb("shell", "am", "force-stop", package)
            adb("shell", "wm", "user-rotation", "lock", "0")
            adb("logcat", "-c")
            adb("shell", "monkey", "-p", package, "1")
            wait(lambda: tap_node(nodes(), "Recover Autosave"), 90, "Recover Autosave after process death")
            wait(lambda: "restore=ready tracks=11 clips=6 decoded=6" in projectlog(),
                 240, "the recovered edit and all six decoded audio clips")
            print("PASS Android: background autosave, unchanged named document, force-stop and full audio recovery")
    finally:
        try:
            adb("shell", "uiautomator", "dump", "/data/local/tmp/apex-final.xml")
            (evidence/"window.xml").write_text(adb("shell", "cat", "/data/local/tmp/apex-final.xml"))
        except subprocess.SubprocessError:
            pass
        (evidence/"logcat.txt").write_text(adb("logcat", "-d"))
        subprocess.run(["adb", "pull", "/data/anr", str(evidence/"anr")], check=False, timeout=30)
        (evidence/"last-anr.txt").write_text(adb("shell", "dumpsys", "activity", "lastanr"))
        screenshot(evidence/"final.png")


if __name__ == "__main__":
    main()
