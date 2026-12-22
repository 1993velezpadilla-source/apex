"""Build with Xcode, CMake, Python 3.11+ with pip, and JUCE 8.0.12 on macOS.

Use an Xcode account already configured on this Mac. Xcode can update the
team's signing assets. Only --register-device opts into device registration.
The IPA contains a personal provisioning profile. Keep it private and install
it directly with Xcode or Apple Configurator without signing it again.
"""
import argparse
import os
from pathlib import Path
import plistlib
import re
import subprocess
import sys
import tempfile

import check_signed_ipa
import project_bundle
import sign_auv3_host

SOURCE = Path(__file__).resolve().parent


def options(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--team", required=True, help="10-character Apple development team ID")
    parser.add_argument("--juce", required=True, type=Path, help="Local JUCE 8.0.12 root")
    parser.add_argument("--bundle", default="com.xziel.apex", help="Explicit App ID bundle identifier")
    parser.add_argument("--device", help="UDID of a connected iPad or iPhone")
    parser.add_argument("--register-device", action="store_true", help="Allow Xcode to register that device")
    parser.add_argument("--output", type=Path, default=Path("APEX-Development.ipa"))
    args = parser.parse_args(argv)
    if not re.fullmatch(r"[A-Z0-9]{10}", args.team):
        parser.error("Expected a 10-character Apple team ID")
    if not re.fullmatch(r"[a-zA-Z0-9-]+(?:[.][a-zA-Z0-9-]+)+", args.bundle):
        parser.error("Expected an explicit bundle identifier")
    if args.device is not None and not re.fullmatch(r"[A-Fa-f0-9]{8}-[A-Fa-f0-9]{16}|[A-Fa-f0-9]{40}", args.device):
        parser.error("Expected a physical device UDID")
    if args.register_device and not args.device:
        parser.error("--register-device requires --device")
    args.juce = args.juce.expanduser().resolve()
    source = args.juce / "CMakeLists.txt"
    if not source.is_file() or not re.search(r"project\(JUCE\s+VERSION\s+8\.0\.12\b", source.read_text()):
        parser.error("--juce must point to an existing JUCE 8.0.12 checkout")
    args.output = args.output.expanduser().absolute()
    if args.output.suffix.lower() != ".ipa" or not args.output.parent.is_dir() or os.path.lexists(args.output):
        parser.error("Choose a new .ipa filename in an existing directory")
    return args


def build(args, root):
    if sys.version_info < (3, 11):
        raise SystemExit("The pinned iOS packages need Python 3.11 or newer with pip")
    subprocess.run(["cmake", "-S", SOURCE, "-B", root, "-G", "Xcode",
                    f"-DPython3_EXECUTABLE={sys.executable}",
                    "-DCMAKE_SYSTEM_NAME=iOS", "-DCMAKE_OSX_DEPLOYMENT_TARGET=15.0",
                    "-DCMAKE_OSX_SYSROOT=iphoneos", "-DCMAKE_OSX_ARCHITECTURES=arm64",
                    "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY",
                    f"-DJUCE_ROOT={args.juce}", f"-DAPEX_IOS_TEAM_ID={args.team}",
                    f"-DAPEX_IOS_BUNDLE_ID={args.bundle}"], check=True)
    sign_auv3_host.check_request(root / "APEX.entitlements")
    destination = f"platform=iOS,id={args.device}" if args.device else "generic/platform=iOS"
    registration = ["-allowProvisioningDeviceRegistration"] if args.register_device else []
    subprocess.run(["xcodebuild", "-project", root / "APEX.xcodeproj", "-scheme", "APEX",
                    "-configuration", "Release", "-sdk", "iphoneos", "-destination", destination,
                    "-derivedDataPath", root / "DerivedData", "-allowProvisioningUpdates",
                    *registration, "COMPILER_INDEX_STORE_ENABLE=NO", "build"], check=True)
    apps = {p.resolve() for p in root.rglob("APEX.app") if (p / "APEX").is_file()}
    if len(apps) != 1:
        raise SystemExit("Expected one APEX device app in the fresh Xcode build")
    return apps.pop()


def package(args, app, staging):
    copy = staging / "Payload" / "APEX.app"
    copy.parent.mkdir()
    subprocess.run(["ditto", "--norsrc", "--noextattr", app, copy], check=True)
    info = project_bundle.load(copy / "Info.plist")
    if info.get("CFBundleIdentifier") != args.bundle or info.get("DTPlatformName") != "iphoneos":
        raise SystemExit("Unexpected device platform or bundle identifier")
    project_bundle.verify_mobile_app(copy, info)
    sign_auv3_host.verify_provisioned(copy)
    profile = plistlib.loads(sign_auv3_host.run(
        "Reading profile", "security", "cms", "-D", "-i", copy / "embedded.mobileprovision"))
    if args.team not in profile.get("TeamIdentifier", []) or profile.get("Entitlements", {}).get("get-task-allow") is not True:
        raise SystemExit("Expected an Apple Development profile for the selected team")
    if args.device and args.device.upper() not in {d.upper() for d in profile.get("ProvisionedDevices", [])}:
        raise SystemExit("The profile does not include the selected device")
    ipa = staging / "APEX.ipa"
    subprocess.run(["zip", "-qryX", ipa, "Payload"], cwd=staging, check=True)
    if not check_signed_ipa.inspect(ipa):
        raise SystemExit("AUv3 metadata check failed on the final IPA")
    # The staging directory is on the destination volume. Publish atomically,
    # without overwriting a file created while the build was running.
    ipa.chmod(0o600)
    os.link(ipa, args.output)


def main(argv):
    args = options(argv)
    if sys.platform != "darwin":
        raise SystemExit("This build requires Xcode on macOS")
    with tempfile.TemporaryDirectory(prefix="apex-ios-") as build_dir:
        app = build(args, Path(build_dir))
        with tempfile.TemporaryDirectory(dir=args.output.parent) as staging:
            package(args, app, Path(staging))
    print("Development IPA ready:", args.output)


if __name__ == "__main__":
    try:
        main(sys.argv[1:])
    except subprocess.CalledProcessError as error:
        raise SystemExit(f"{error.cmd[0]} failed. See the local build diagnostics above.") from None
    except (OSError, ValueError, plistlib.InvalidFileException):
        raise SystemExit("Could not read or publish the local build. Check tools, paths and output filename.") from None
