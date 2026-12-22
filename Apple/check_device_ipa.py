"""Audit an APEX phone/tablet IPA before handing it to a development signer."""
from pathlib import Path, PurePosixPath
import hashlib
import plistlib
import struct
import subprocess
import zipfile

from project_bundle import verify_mobile_app

ROOT = "Payload/APEX.app/"
ARM64 = 0x0100000C
IOS = 2


def check_binary(data, name, kind):
    # Both SDKs generate arm64. Verify the actual load command for every
    # bundled executable, including Python extension modules.
    # Some device XCFrameworks (Python included) wrap the only arm64
    # slice in a universal header. Validate its table before reading Mach-O.
    if len(data) < 32:
        raise ValueError(f"{name} has a truncated header")
    fat, slices = struct.unpack_from(">II", data)
    if fat in (0xCAFEBABE, 0xCAFEBABF):
        layout = ">IIIII" if fat == 0xCAFEBABE else ">IIQQII"
        end = 8 + struct.calcsize(layout)
        if slices != 1 or end > len(data):
            raise ValueError(f"{name} must have exactly one arm64 slice")
        cpu, _, offset, length, align, *_ = struct.unpack_from(layout, data, 8)
        if (cpu != ARM64 or offset < end or length < 32 or offset + length > len(data)
                or align > 31 or offset % (1 << align)):
            raise ValueError(f"{name} has an invalid arm64 slice")
        data = memoryview(data)[offset:offset+length]
    magic, cpu, _, filetype, count, size, _, _ = struct.unpack_from("<8I", data)
    if (magic, cpu, filetype) != (0xFEEDFACF, ARM64, kind):
        raise ValueError(f"{name} must be a native arm64 Mach-O of type {kind}")
    offset = 32
    end = offset + size
    if end > len(data):
        raise ValueError(f"{name} has a truncated load-command table")
    platforms = []
    for _ in range(count):
        cmd, length = struct.unpack_from("<II", data, offset)
        if length < 8 or offset + length > end:
            raise ValueError(f"{name} has a bad load command")
        if cmd == 0x32 and length >= 24:  # LC_BUILD_VERSION
            platforms.append(struct.unpack_from("<I", data, offset + 8)[0])
        elif cmd == 0x25 and length >= 16:  # LC_VERSION_MIN_IPHONEOS
            platforms.append(IOS)
        offset += length
    if offset != end or platforms != [IOS]:
        raise ValueError(f"{name} is not an iOS device binary, platforms={platforms}")


def check_au_request(executable, inspector):
    # codesign verifies the signature on macOS before packaging. This checks
    # what our in-app diagnostic can actually read after packaging, on any OS.
    result = subprocess.run([inspector], input=executable, capture_output=True)
    if result.returncode != 0:
        raise ValueError("The packaged APEX executable has no readable signing request")
    if plistlib.loads(result.stdout).get("inter-app-audio") is not True:
        raise ValueError("Missing inter-app-audio in the packaged APEX signature")


def check_archive(path, inspector=None):
    with zipfile.ZipFile(path) as z:
        names = z.namelist()
        if len(set(names)) != len(names) or any(
            (n != "Payload/" and not n.startswith(ROOT)) or ".." in PurePosixPath(n).parts
            for n in names
        ):
            raise ValueError("Expected a single Payload/APEX.app")
        if z.testzip() is not None:
            raise ValueError("Bad archive CRC")
        info = plistlib.loads(z.read(ROOT + "Info.plist"))
        verify_mobile_app(path, info)
        for key, expected in {"CFBundleIdentifier": "com.xziel.apex", "CFBundleExecutable": "APEX",
                              "DTPlatformName": "iphoneos", "CFBundlePackageType": "APPL",
                              "CFBundleSupportedPlatforms": ["iPhoneOS"], "UIFileSharingEnabled": True}.items():
            if info.get(key) != expected:
                raise ValueError(f"Expected {key} = {expected}, found {info.get(key)}")
        if ROOT + "embedded.mobileprovision" in names:
            raise ValueError("Expected an unprovisioned build")
        if not (z.getinfo(ROOT + "APEX").external_attr >> 16) & 0o111:
            raise ValueError("App executable lost its Unix mode")
        executable = z.read(ROOT + "APEX")
        check_binary(executable, "APEX", 2)
        if inspector is not None:
            check_au_request(executable, inspector)
            print("PASS packaged AUv3 signing request (local provisioning still required)")
        frameworks = {p.split("/")[3] for p in names
                      if p.startswith(ROOT + "Frameworks/") and p.split("/")[3].endswith(".framework")}
        if "Python.framework" not in frameworks or ROOT + "LinkPackages/apex_link_audio.py" not in names:
            raise ValueError("Missing Link Audio runtime")
        for fw in sorted(frameworks):
            base = ROOT + "Frameworks/" + fw + "/"
            executable = plistlib.loads(z.read(base + "Info.plist"))["CFBundleExecutable"]
            check_binary(z.read(base + executable), fw, 6)
        print(f"PASS {path.name} / arm64 iPhoneOS / minimum {info['MinimumOSVersion']} / "
              f"iPhone + iPad / 4 orientations / microphone / {len(frameworks)} frameworks")
        print("SHA256", hashlib.sha256(path.read_bytes()).hexdigest())


if __name__ == "__main__":
    import argparse
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("ipa", type=Path)
    parser.add_argument("--inspector", type=Path)
    options = parser.parse_args()
    check_archive(options.ipa, options.inspector)
