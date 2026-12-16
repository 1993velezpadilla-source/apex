"""Verify legacy coexistence and in-place update of the full ARM64 app on an emulator.

Uses disposable certificates inside the emulator job. No QA-signed APK is published.
"""
import argparse
import hashlib
import os
from pathlib import Path
import re
import subprocess
import tempfile
import wave
import xml.etree.ElementTree as ET

PREVIEW = "com.xziel.apex.preview"
LEGACY = "com.xziel.apex.projects.r49540438399a1"


def run(*cmd):
    result = subprocess.run(cmd, text=True, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
    if result.returncode:
        raise RuntimeError(f"{Path(cmd[0]).name} failed: {result.stdout.strip()}")
    return result.stdout.strip()


def shell(*cmd):
    return run("adb", "shell", *cmd)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("aligned", type=Path)
    args = parser.parse_args()
    sdk = Path(os.environ["ANDROID_HOME"])
    tools = sdk / "build-tools/35.0.0"
    framework = sdk / "platforms/android-35/android.jar"
    manifest = run(tools / "aapt", "dump", "badging", args.aligned)
    version = int(re.search(r"^package: name='com\.xziel\.apex\.preview' versionCode='(\d+)'", manifest).group(1))
    assert version > 1

    with tempfile.TemporaryDirectory() as directory:
        tmp = Path(directory)
        def key(alias):
            dest = tmp / (alias + ".p12")
            run("keytool", "-genkeypair", "-alias", alias, "-keyalg", "RSA",
                "-dname", "CN=APEX disposable emulator test", "-validity", "2",
                "-keystore", dest, "-storepass", "android")
            return dest

        def sign(source, label, store):
            result = tmp / (label + ".apk")
            run(tools / "apksigner", "sign", "--ks", store, "--ks-pass", "pass:android",
                "--out", result, source)
            return result

        def previous(package, authority, code, store):
            ns = "http://schemas.android.com/apk/res/android"
            a = lambda name: "{" + ns + "}" + name
            root = ET.Element("manifest", {"package": package, a("versionCode"): str(code)})
            ET.SubElement(root, "uses-sdk", {a("minSdkVersion"): "26", a("targetSdkVersion"): "35"})
            app = ET.SubElement(root, "application", {a("hasCode"): "false"})
            ET.SubElement(app, "provider", {a("name"): "android.content.ContentProvider",
                         a("authorities"): authority, a("exported"): "false"})
            xml = tmp / "AndroidManifest.xml"
            ET.ElementTree(root).write(xml, encoding="utf-8", xml_declaration=True)
            unsigned = tmp / (package + ".zip")
            run(tools / "aapt", "package", "-M", xml, "-I", framework, "-F", unsigned)
            return sign(unsigned, package, store)

        original_key, preview_key = key("legacy"), key("preview")
        old = previous(LEGACY, "com.xziel.apex.fulltest.sharingcontentprovider", 1, original_key)
        initial = previous(PREVIEW, PREVIEW + ".sharingcontentprovider", version - 1, preview_key)
        update = sign(args.aligned, "full-update", preview_key)
        wrong = sign(args.aligned, "wrong-signer", original_key)
        run("adb", "root")
        run("adb", "wait-for-device")
        assert shell("id", "-u") == "0", "Expected userdebug emulator"
        run("adb", "install", old)
        run("adb", "install", initial)

        # Put a project and PCM audio into both private app sandboxes.
        project = tmp / "song.dawproj"
        project.write_text('<DAWProject><Clips><AudioClip sourceFile="voice.wav"/></Clips></DAWProject>')
        audio = tmp / "voice.wav"
        with wave.open(str(audio), "wb") as out:
            out.setparams((1, 2, 48000, 0, "NONE", "NONE"))
            out.writeframes(bytes(range(256)) * 16)
        uid_before = {}
        def files(package):
            return "/data/user/0/" + package + "/files/APEX/Projects/update-test"
        for pkg in (PREVIEW, LEGACY):
            uid_before[pkg] = shell("stat", "-c", "%u", "/data/user/0/" + pkg)
            shell("mkdir", "-p", files(pkg))
            for source in (project, audio):
                run("adb", "push", source, files(pkg) + "/" + source.name)
            shell("chown", "-R", uid_before[pkg] + ":" + uid_before[pkg], "/data/user/0/" + pkg + "/files")
        invalid = subprocess.run(["adb", "install", "-r", wrong], text=True,
                                 stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        assert invalid.returncode and "INSTALL_FAILED_UPDATE_INCOMPATIBLE" in invalid.stdout, invalid.stdout
        run("adb", "install", "-r", update)
        assert "versionCode=" + str(version) + " " in shell("dumpsys", "package", PREVIEW)
        for pkg in (PREVIEW, LEGACY):
            assert run("adb", "shell", "pm", "path", pkg).startswith("package:")
            assert shell("stat", "-c", "%u", "/data/user/0/" + pkg) == uid_before[pkg]
            for source in (project, audio):
                assert shell("sha256sum", files(pkg) + "/" + source.name).split()[0] == hashlib.sha256(source.read_bytes()).hexdigest()
        print(f"PASS: full APEX Preview {version-1} -> {version}, previous installation retained, "
              "two app UIDs and four private project/audio files preserved, wrong signer rejected.")


if __name__ == "__main__":
    main()
