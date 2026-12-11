#!/usr/bin/env python3
"""Execute the actual APEX readers/NDK MediaCodec in a running Android emulator."""
import argparse
from pathlib import Path
import shlex
import subprocess


def adb(*args, **kwargs):
    return subprocess.run(["adb", *args], check=True, **kwargs)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--binary", required=True, type=Path)
    parser.add_argument("--codecs-dir", required=True, type=Path)
    parser.add_argument("--fixtures", required=True, type=Path)
    parser.add_argument("--log", required=True, type=Path)
    args = parser.parse_args()
    device = "/data/local/tmp/apex-audio-import"
    adb("wait-for-device")
    adb("shell", "mkdir", "-p", device + "/fixtures")
    adb("push", str(args.binary.resolve()), device + "/ApexAudioImportProbe")
    adb("push", str((args.codecs_dir / "libApexImportOpus.so").resolve()), device + "/libApexImportOpus.so")
    adb("push", str(args.fixtures.resolve()) + "/.", device + "/fixtures/")
    adb("shell", "chmod", "755", device + "/ApexAudioImportProbe")
    args.log.parent.mkdir(parents=True, exist_ok=True)
    command = "LD_LIBRARY_PATH=" + shlex.quote(device) + " " + shlex.quote(device + "/ApexAudioImportProbe") + " " + shlex.quote(device + "/fixtures")
    result = subprocess.run(["adb", "shell", command], capture_output=True, text=True, timeout=600)
    output = result.stdout + result.stderr
    args.log.write_text(output, encoding="utf-8")
    print(output)
    if result.returncode != 0 or "failures=0" not in output or "Audio import regression:" not in output:
        raise SystemExit("Native Android audio import regression failed; see the complete decoder log.")


if __name__ == "__main__":
    main()
