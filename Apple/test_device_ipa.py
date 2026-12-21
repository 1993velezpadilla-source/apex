"""Exercise the device checks on Linux without an Xcode installation."""
import copy
from pathlib import Path
import plistlib
import struct
import tempfile
import unittest
import zipfile

from check_device_ipa import ARM64, ROOT, check_archive


def binary(kind, platform=2):
    return struct.pack("<14I", 0xFEEDFACF, ARM64, 0, kind, 1, 24, 0, 0, 0x32, 24, platform, 0, 0, 0)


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
