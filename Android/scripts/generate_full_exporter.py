#!/usr/bin/env python3
"""Generate a *compile experiment* for the REAL Windows APEX desktop sources.

This is an isolated JUCE Android Studio exporter targeting existing APEX
Main.cpp/MainComponent.cpp and every source listed in the canonical .jucer.
Do not confuse a successful XML export with an installable or usable DAW.
"""
from __future__ import annotations

import argparse
import os
from pathlib import Path
import sys
import xml.etree.ElementTree as ET


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--repo-root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--benchmark-x86", action="store_true")
    parser.add_argument("--lite", action="store_true",
                        default=os.environ.get("APEX_ANDROID_LITE") == "1")
    parser.add_argument("--emulator", action="store_true",
                        help="Build the uninstrumented Lite app for an x86_64 emulator")
    args = parser.parse_args()
    if args.emulator and not args.lite:
        parser.error("--emulator requires --lite")
    if args.lite and args.benchmark_x86:
        parser.error("The benchmark harness uses its own application ID")
    repo = args.repo_root.resolve()
    original = repo / "My DAW" / "DAW_Core" / "DAW_Core.jucer"
    output = original.with_name("DAW_Core_AndroidFull.jucer")
    if not original.is_file():
        print(f"ERROR: missing canonical desktop .jucer: {original}", file=sys.stderr)
        return 1

    tree = ET.parse(original)
    root = tree.getroot()
    if root.tag != "JUCERPROJECT":
        raise ValueError(f"Expected JUCERPROJECT, got {root.tag}")
    # Mobile GUI PRs produce a DIFFERENT Android application ID. The portrait
    # preview can be installed alongside an existing full-shell APK, without
    # deleting or overwriting the user's saved Android test projects.
    portrait_preview = (os.environ.get("APEX_ANDROID_PORTRAIT_PREVIEW") == "1"
                        or os.environ.get("GITHUB_REF_NAME", "").startswith("feature/mobile-portrait-"))
    zoom_preview = (os.environ.get("GITHUB_REF_NAME") == "feature/mobile-portrait-zoom-rewrite"
                    and not args.benchmark_x86)
    frame_cache_preview = (os.environ.get("GITHUB_REF_NAME") == "feature/mobile-portrait-frame-cache"
                           and not args.benchmark_x86)
    tune_preview = (os.environ.get("GITHUB_REF_NAME") == "feature/mobile-portrait-tunelive-20261123"
                    and not args.benchmark_x86)
    # Compare OpenGL in the emulator while the device preview uses the measured Canvas path.
    gpu_arranger = args.benchmark_x86
    if args.lite:
        name, app_id = "APEX Lite", "com.xziel.apex.lite"
    elif tune_preview:
        name, app_id = "APEX Mobile Tune Preview", "com.xziel.apex.tunelivepreview"
    elif frame_cache_preview:
        name, app_id = "APEX Mobile 9.10.0", "com.xziel.apex.framecache"
    elif zoom_preview:
        name, app_id = "APEX Zoom Rewrite 7.1", "com.xziel.apex.zoomrewrite"
    elif portrait_preview or args.benchmark_x86:
        name, app_id = "APEXMobilePortrait", "com.xziel.apex.mobileportrait"
    else:
        name, app_id = "APEXFullAndroid", "com.xziel.apex.fulltest"
    stable_preview = os.environ.get("APEX_STABLE_PREVIEW") == "1"
    if stable_preview:
        if args.benchmark_x86 or app_id != "com.xziel.apex.fulltest":
            raise ValueError("Stable preview requires the original ARM64 exporter")
        name = "APEX Preview"
    root.set("name", name)
    root.set("bundleIdentifier", app_id)
    root.set("version", "0.1.0")
    # Do not let this experimental build generate VST3/ASIO host code on Android.
    defines = [
        flag for flag in root.get("defines", "").split()
        if not flag.startswith(("JUCE_ASIO=", "JUCE_PLUGINHOST_VST3="))
    ]
    # Android uses in-process JUCE/native plugins, not the Windows
    # subprocess/VST3 sandbox. The original Windows .jucer is NOT modified.
    defines.extend([
        "JUCE_ASIO=0",
        "JUCE_PLUGINHOST_VST3=0",
        "JUCE_USE_MP3AUDIOFORMAT=1",
        "APEX_ENABLE_PLUGIN_SANDBOX=0",
        f"APEX_ANDROID_UI_BENCHMARK={int(args.benchmark_x86)}",
        f"APEX_ANDROID_GPU_ARRANGER={int(gpu_arranger)}",
        "APEX_ANDROID_DIRECT_TIMELINE=1",
        "APEX_RUNTIME_PROFILES=1",
    ])
    if args.lite:
        defines.append("APEX_LITE=1")
    root.set("defines", " ".join(defines))

    modules = root.find("MODULES")
    exports = root.find("EXPORTFORMATS")
    if modules is None or exports is None:
        raise ValueError("Canonical .jucer missing MODULES/EXPORTFORMATS")

    if gpu_arranger and not any(m.get("id") == "juce_opengl" for m in modules.findall("MODULE")):
        ET.SubElement(modules, "MODULE", {
            "id": "juce_opengl", "showAllCode": "1",
            "useLocalCopy": "0", "useGlobalPath": "0",
        })

    for exporter in list(exports):
        exports.remove(exporter)
    android = ET.SubElement(
        exports, "ANDROIDSTUDIO",
        {
            "targetFolder": "Builds/AndroidFull",
            "androidMinimumSDK": "26",
            "androidAdditionalResourceFolders": "Assets/Brand/android-lite" if args.lite else "Assets/Brand/android",
            "microphonePermissionNeeded": "1",
            "androidEnableContentSharing": "1",
            "externalLibraries": "jnigraphics;mediandk",
        },
    )
    if args.lite:
        android.set("androidVersionCode", str(int(os.getenv("GITHUB_RUN_NUMBER", "1"))))
    if stable_preview:
        run_number = int(os.environ["GITHUB_RUN_NUMBER"])
        attempt = int(os.environ["GITHUB_RUN_ATTEMPT"])
        version_code = run_number * 100 + attempt
        if not (run_number > 0 and 0 < attempt < 100 and version_code <= 2100000000):
            raise ValueError("Invalid Android preview version code")
        android.set("androidVersionCode", str(version_code))
        # The Preview panel must identify the exact APK in a take screenshot.
        root.set("defines", " ".join([*defines, f"APEX_PREVIEW_BUILD={version_code}"]))
    # Projucer's Android exporter emits headerPath relative to the generated
    # Builds/AndroidFull directory (and then prefixes ../ from app/).
    # Two parent segments are needed to reach DAW_Core/Source from Builds.
    # Verified against the Android clang++ -I commands in the first ARM64 log.
    shared_headers = ";".join((
        "../../Source/ThirdParty",
        "../../Source/ThirdParty/signalsmith-stretch",
        "../../Source/ThirdParty/signalsmith-stretch/include",
        "../../Source/ThirdParty/signalsmith-linear",
    ))
    configs = ET.SubElement(android, "CONFIGURATIONS")
    architecture = "x86_64" if args.benchmark_x86 or args.emulator else "arm64-v8a"
    ET.SubElement(configs, "CONFIGURATION", {
        "name": "Debug", "isDebug": "1", "androidArchitectures": architecture,
        "optimisation": "1", "linkTimeOptimisation": "0",
        "headerPath": shared_headers,
    })
    ET.SubElement(configs, "CONFIGURATION", {
        "name": "Release", "isDebug": "0", "androidArchitectures": architecture, "optimisation": "3",
        "headerPath": shared_headers,
    })
    paths = ET.SubElement(android, "MODULEPATHS")
    for module in modules.findall("MODULE"):
        ident = module.get("id")
        if not ident:
            raise ValueError("Module without ID")
        ET.SubElement(paths, "MODULEPATH", {
            "id": ident, "path": "../../third_party/JUCE/modules",
        })

    # Report missing APEX source files, without silently removing any modules.
    listed = root.findall(".//FILE")
    missing = []
    compiled = 0
    android_excluded = []
    android_utf8_remapped = []
    # Some original Windows translation units are UTF-16 LE. Android's Clang
    # rejects their BOM; convert into a generated UTF-8 sibling and point ONLY
    # the generated Android exporter at it (never rewrite canonical sources).
    utf16_windows_units = {
        "Builds/VisualStudio2026/ArrangementEditor/AutomationImplementations.cpp",
    }
    # Windows' SEH (__try/__except) + ASIO wrappers are not Android source:
    # JUCE's Android AudioIODevice backend handles Android/USB audio instead.
    # This changes ONLY the generated exporter. Windows .jucer stays intact.
    windows_only_translation_units = {
        "Source/DeviceCore/SafeAsioDeviceTypeCore.cpp",
        # This original file is an empty UTF-16 Windows IDE placeholder.
        # Clang cannot read its malformed trailing UTF-16 code unit.
        "Builds/VisualStudio2026/ArrangementEditor/AutomationImplementations.cpp",
    }
    for entry in listed:
        relative = entry.get("file")
        if relative is None:
            continue
        source_path = original.parent / relative
        if not source_path.exists():
            missing.append(relative)
            continue
        if relative in windows_only_translation_units:
            entry.set("compile", "0")
            android_excluded.append(relative)
        if relative in utf16_windows_units and entry.get("compile") == "1":
            data = source_path.read_bytes()
            if data.startswith((b"\xff\xfe", b"\xfe\xff")):
                decoded = data.decode("utf-16")
            else:
                decoded = data.decode("utf-8-sig")
            utf8_copy = source_path.with_name(source_path.stem + "_AndroidUTF8.cpp")
            utf8_copy.write_bytes(decoded.encode("utf-8"))
            entry.set("file", utf8_copy.relative_to(original.parent).as_posix())
            android_utf8_remapped.append(relative)
        if entry.get("compile") == "1":
            compiled += 1

    if hasattr(ET, "indent"):
        ET.indent(tree, space="  ")
    tree.write(output, encoding="utf-8", xml_declaration=True)
    print(f"Android Full exporter: {output}")
    print(f"Portrait-first separate-install preview: {portrait_preview}; package={root.get('bundleIdentifier')}")
    print(f"Desktop files retained: {len(listed)}; translation units: {compiled}")
    print(f"Windows-only translation units excluded from Android: {len(android_excluded)}")
    for path in android_excluded:
        print(f"  ANDROID-EXCLUDED {path}")
    print(f"UTF-16 source units remapped to generated UTF-8 copies: {len(android_utf8_remapped)}")
    for path in android_utf8_remapped:
        print(f"  ANDROID-UTF8 {path}")
    print(f"Missing original source files: {len(missing)}")
    for path in missing[:40]:
        print(f"  MISSING {path}")
    if len(missing) > 40:
        print(f"  ... {len(missing) - 40} additional missing files")
    print("WARNING: Projucer export is not a build; full APEX remains UNVERIFIED.")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
