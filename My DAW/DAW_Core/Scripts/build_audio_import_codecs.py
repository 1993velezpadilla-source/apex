#!/usr/bin/env python3
"""Build and package pinned Opus decoding; no external codec install is required."""
import argparse
from pathlib import Path
import subprocess


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--build", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    parser.add_argument("--android-ndk", type=Path)
    parser.add_argument("--abi", default="arm64-v8a")
    args = parser.parse_args()
    source = Path(__file__).resolve().parents[1] / "Dependencies/AudioImportCodecs"
    command = ["cmake", "-S", str(source), "-B", str(args.build.resolve()),
               "-DCMAKE_BUILD_TYPE=Release", "-DCMAKE_POLICY_VERSION_MINIMUM=3.5"]
    if args.android_ndk:
        command += ["-G", "Ninja", "-DCMAKE_TOOLCHAIN_FILE=" + str(args.android_ndk.resolve() / "build/cmake/android.toolchain.cmake"),
                    "-DANDROID_ABI=" + args.abi, "-DANDROID_PLATFORM=android-26"]
    subprocess.run(command, check=True)
    subprocess.run(["cmake", "--build", str(args.build.resolve()), "--config", "Release",
                    "--target", "ApexImportOpus", "--parallel", "2"], check=True)
    subprocess.run(["cmake", "--install", str(args.build.resolve()), "--config", "Release",
                    "--component", "ApexRuntime", "--prefix", str(args.output.resolve())], check=True)


if __name__ == "__main__":
    main()
