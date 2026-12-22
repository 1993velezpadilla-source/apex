"""Exercise the device checks on Linux without an Xcode installation."""
import copy
from pathlib import Path
import plistlib
import struct
import subprocess
import tempfile
import unittest
import zipfile

from check_device_ipa import ARM64, ROOT, check_archive, check_binary, check_au_request


def binary(kind, platform=2):
    return struct.pack("<14I", 0xFEEDFACF, ARM64, 0, kind, 1, 24, 0, 0, 0x32, 24, platform, 0, 0, 0)


def signed_fixture(request=None, der=False):
    # Minimal load command, directory and optional entitlement slots.
    slots = [(0, 0xfade0c02, b"")]
    if request is not None:
        slots.append((5, 0xfade7171, plistlib.dumps(request)))
    if der:
        slots.append((7, 0xfade7172, b"stub"))
    indexes = blobs = b""
    start = 12 + 8 * len(slots)
    for slot, magic, content in slots:
        indexes += struct.pack(">2I", slot, start + len(blobs))
        blobs += struct.pack(">2I", magic, 8 + len(content)) + content
    sig = struct.pack(">3I", 0xfade0cc0, start + len(blobs), len(slots)) + indexes + blobs
    header = struct.pack("<12I", 0xfeedfacf, ARM64, 0, 2, 1, 16, 0, 0, 0x1d, 16, 48, len(sig))
    return header + sig


class HostSigning(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        tmp = tempfile.TemporaryDirectory()
        cls.addClassCleanup(tmp.cleanup)
        cls.reader = Path(tmp.name) / "inspect-claims"
        subprocess.run(["c++", "-std=c++17", "-Wall", "-Wextra", "-Werror",
                        str(Path(__file__).with_name("test_host_signing.cpp")), "-o", cls.reader], check=True)

    def test_profile_hints_are_diagnostic_only(self):
        subprocess.run([self.reader, "--test-profile"], check=True)

    def test_packaged_request(self):
        valid = signed_fixture({"inter-app-audio": True}, der=True)
        check_au_request(valid, self.reader)
        for claims in ({}, {"inter-app-audio": False}, {"inter-app-audio": "true"},
                       {"other": "inter-app-audio"}):
            with self.subTest(claims=claims), self.assertRaises(ValueError):
                check_au_request(signed_fixture(claims), self.reader)

    def test_missing_and_unknown_are_different(self):
        self.assertEqual(subprocess.run([self.reader], input=signed_fixture()).returncode, 2)
        valid = signed_fixture({"inter-app-audio": True})
        malformed = [b"", binary(2), signed_fixture(der=True), valid[:-1]]
        for offset in (0, 4, 16, 20, 36, 40, 44, 48, 52, 56, 64, 72, 80, 84, 88):
            malformed.append(valid[:offset] + b"\xff" * 4 + valid[offset+4:])
        for i, data in enumerate(malformed):
            with self.subTest(i=i):
                self.assertEqual(subprocess.run([self.reader], input=data).returncode, 3)


class DeviceIPA(unittest.TestCase):
    def setUp(self):
        self.info = dict(CFBundleIdentifier="com.xziel.apex", CFBundleExecutable="APEX",
                         DTPlatformName="iphoneos", CFBundlePackageType="APPL",
                         CFBundleSupportedPlatforms=["iPhoneOS"], UIFileSharingEnabled=True,
                         NSMicrophoneUsageDescription="Record a take", UIDeviceFamily=[1, 2],
                         UILaunchStoryboardName="LaunchScreen", MinimumOSVersion="15.0",
                         UISupportedInterfaceOrientations=["UIInterfaceOrientation" + part for part in
                            ("Portrait", "PortraitUpsideDown", "LandscapeLeft", "LandscapeRight")])

    def check(self, app=2, framework=2, mode=0o755):
        with tempfile.TemporaryDirectory() as tmp:
            path = Path(tmp, "fixture.ipa")
            with zipfile.ZipFile(path, "w") as z:
                z.writestr(ROOT + "Info.plist", plistlib.dumps(self.info))
                entry = zipfile.ZipInfo(ROOT + "APEX")
                entry.external_attr = mode << 16
                z.writestr(entry, binary(2, app))
                fw = ROOT + "Frameworks/Python.framework/"
                z.writestr(fw + "Info.plist", plistlib.dumps({"CFBundleExecutable": "Python"}))
                z.writestr(fw + "Python", binary(6, framework))
                z.writestr(ROOT + "LinkPackages/apex_link_audio.py", "")
            check_archive(path)

    def test_valid(self):
        self.check()

    def test_universal_framework(self):
        def wrapped(platform=2, cpu=ARM64, start=64, declared=56, count=1, alignment=6):
            header = struct.pack(">7I", 0xcafebabe, count, cpu, 0, start, declared, alignment)
            return header.ljust(64, b"\0") + binary(6, platform)
        check_binary(wrapped(), "Python", 6)
        for params in ({"platform": 7}, {"start": 0}, {"start": 63}, {"declared": 200},
                       {"cpu": 0x01000007}, {"count": 2}, {"alignment": 99}):
            with self.subTest(**params), self.assertRaises(ValueError):
                check_binary(wrapped(**params), "Python", 6)

    def test_mixed_builds(self):
        for options in ({"app": 7}, {"framework": 7}, {"mode": 0o644}):
            with self.subTest(options=options), self.assertRaises(ValueError):
                self.check(**options)

    def test_info(self):
        original = copy.deepcopy(self.info)
        for key, value in (("UIDeviceFamily", [2]), ("UIRequiresFullScreen", True),
                           ("NSMicrophoneUsageDescription", ""), ("DTPlatformName", "iphonesimulator"),
                           ("UISupportedInterfaceOrientations", [])):
            self.info = dict(original, **{key: value})
            with self.subTest(key=key), self.assertRaises(ValueError):
                self.check()


if __name__ == "__main__":
    unittest.main()
