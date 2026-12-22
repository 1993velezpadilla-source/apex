"""Test the local build workflow without Apple credentials or a connected device."""
from contextlib import redirect_stderr, redirect_stdout
import io
from pathlib import Path
import plistlib
import shutil
import subprocess
import tempfile
import unittest
from unittest.mock import patch
import zipfile

import build_provisioned as tool
import test_signed_ipa as fixture

TEAM = "ABCDE12345"
DEVICE = "00000000-ABCDEF1234567890"
RUN = subprocess.run


class LocalBuild(unittest.TestCase):
    def setUp(self):
        workspace = tempfile.TemporaryDirectory()
        self.addCleanup(workspace.cleanup)
        self.root = Path(workspace.name)
        self.output = self.root / "Development build.ipa"
        self.juce = self.root / "JUCE local"
        self.juce.mkdir()
        (self.juce / "CMakeLists.txt").write_text("project(JUCE VERSION 8.0.12 LANGUAGES C CXX)")
        self.options = ["--team", TEAM, "--juce", str(self.juce), "--bundle", fixture.BUNDLE,
                        "--output", str(self.output)]
        self.cmds = []
        self.executable = fixture.executable()
        self.profile = {"TeamIdentifier": [TEAM], "Entitlements": {"get-task-allow": True},
                        "ProvisionedDevices": [DEVICE]}

    def command(self, command, **kwargs):
        self.assertTrue(kwargs["check"])
        self.cmds.append(command)
        if command[0] == "cmake":
            self.build = command[command.index("-B")+1]
            (self.build / "APEX.entitlements").write_bytes(plistlib.dumps({fixture.HOST: True}))
        elif command[0] == "xcodebuild":
            app = self.build / "APEX.app"
            app.mkdir()
            info = dict(CFBundleIdentifier=fixture.BUNDLE, CFBundleExecutable="APEX",
                        DTPlatformName="iphoneos", NSMicrophoneUsageDescription="Test",
                        UIDeviceFamily=[1, 2], UILaunchStoryboardName="LaunchScreen",
                        UISupportedInterfaceOrientations=["UIInterfaceOrientation"+key for key in
                            ("Portrait", "PortraitUpsideDown", "LandscapeLeft", "LandscapeRight")])
            (app / "Info.plist").write_bytes(plistlib.dumps(info))
            (app / "APEX").write_bytes(self.executable)
            (app / "embedded.mobileprovision").write_bytes(fixture.profile())
        elif command[0] == "ditto":
            shutil.copytree(command[-2], command[-1])
        elif command[0] == "zip":
            return RUN(command, **kwargs)
        else:
            self.fail("Unexpected process")

    def invoke(self, extra=(), failure=None):
        with patch.object(tool.sys, "platform", "darwin"), redirect_stdout(io.StringIO()), \
                patch.object(subprocess, "run", self.command), \
                patch.object(tool.sign_auv3_host, "verify_provisioned", side_effect=failure) as verify, \
                patch.object(tool.sign_auv3_host, "run", return_value=plistlib.dumps(self.profile)):
            tool.main(self.options + list(extra))
            verify.assert_called_once()

    def test_build_and_archive(self):
        self.invoke()
        cmake, xcode, _, _ = self.cmds
        self.assertIn("-DAPEX_IOS_TEAM_ID=" + TEAM, cmake)
        self.assertIn("-DAPEX_IOS_BUNDLE_ID=" + fixture.BUNDLE, cmake)
        self.assertIn("-DJUCE_ROOT=" + str(self.juce), cmake)
        self.assertIn("-DPython3_EXECUTABLE=" + tool.sys.executable, cmake)
        self.assertIn("generic/platform=iOS", xcode)
        self.assertIn("-allowProvisioningUpdates", xcode)
        self.assertNotIn("-allowProvisioningDeviceRegistration", xcode)
        self.assertEqual(xcode[xcode.index("-configuration")+1], "Release")
        self.assertFalse(any("CODE_SIGN" in str(v) for v in cmake + xcode))
        self.assertFalse(self.build.exists())
        with zipfile.ZipFile(self.output) as z:
            self.assertTrue(all(name.startswith("Payload/") for name in z.namelist()))
            self.assertEqual(z.read("Payload/APEX.app/APEX"), self.executable)
        self.assertEqual(set(self.root.iterdir()), {self.output, self.juce})

    def test_incompatible_python_stops_before_xcode(self):
        with patch.object(tool.sys, "version_info", (3, 10)), self.assertRaisesRegex(SystemExit, "3.11"):
            self.invoke()
        self.assertFalse(self.cmds)

    def test_registration_opt_in(self):
        for flag in ([], ["--register-device"]):
            self.cmds.clear()
            self.invoke(["--device", DEVICE] + flag)
            self.assertIn("platform=iOS,id=" + DEVICE, self.cmds[1])
            self.assertEqual("-allowProvisioningDeviceRegistration" in self.cmds[1], bool(flag))
            self.output.unlink()

    def test_refuse_overwrite_or_bad_options(self):
        for extra in (["--register-device"], ["--team", "bad"], ["--bundle", "*.test"],
                      ["--device", "bad"], ["--output", "output.zip"]):
            with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
                tool.options(self.options + extra)
        self.output.write_bytes(b"old")
        with redirect_stderr(io.StringIO()), self.assertRaises(SystemExit):
            self.invoke()
        self.assertEqual(self.output.read_bytes(), b"old")
        self.assertFalse(self.cmds)

    def test_publication_race(self):
        def concurrent_write(_):
            self.output.write_bytes(b"old")
        with self.assertRaises(FileExistsError):
            self.invoke(failure=concurrent_write)
        self.assertEqual(self.output.read_bytes(), b"old")

    def test_failed_checks_never_publish(self):
        with self.assertRaisesRegex(SystemExit, "unsigned"):
            self.invoke(failure=SystemExit("unsigned"))
        self.assertNotIn("zip", [cmd[0] for cmd in self.cmds])
        with self.assertRaisesRegex(SystemExit, "selected device"):
            self.invoke(["--device", "0" * 40])
        self.executable = fixture.executable(der=False)
        with self.assertRaisesRegex(SystemExit, "AUv3 metadata"):
            self.invoke()
        self.profile["TeamIdentifier"] = ["OTHER12345"]
        with self.assertRaisesRegex(SystemExit, "selected team"):
            self.invoke()
        self.assertEqual(set(self.root.iterdir()), {self.juce})


if __name__ == "__main__":
    unittest.main()
