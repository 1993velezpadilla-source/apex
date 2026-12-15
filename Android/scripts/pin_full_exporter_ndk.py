#!/usr/bin/env python3
"""Pin the NDK used by the generated JUCE Android Gradle app.

AGP's implicit default currently requests NDK 28.1, even though CI explicitly
installs 26.3. Avoid an unnecessary network download on every APEX build.
Only the generated AndroidFull app/build.gradle is modified, never the .jucer.
"""
from __future__ import annotations

import os
from pathlib import Path
import re

NDK_VERSION = "26.3.11579264"
APP_GRADLE = (Path(__file__).resolve().parents[2] / "My DAW" / "DAW_Core"
              / "Builds" / "AndroidFull" / "app" / "build.gradle")


def pin_ndk_version(content: str, version: str = NDK_VERSION) -> str:
    # JUCE 8.0.12 emits `ndkVersion ndkVersionString`, not a quoted
    # literal. Replacing only literals inserted a second earlier pin that
    # this later generated assignment immediately overwrote. Match the
    # generated DSL assignment regardless of its value expression, without
    # consuming newlines or matching the ndkVersionString definition.
    existing = re.compile(
        r"(?m)^(?P<indent>[ \t]*)ndkVersion(?:[ \t]*=[ \t]*|[ \t]+)[^\r\n]+(?P<cr>\r?)$")
    match = existing.search(content)
    if match:
        return existing.sub(
            lambda m: f'{m.group("indent")}ndkVersion "{version}"{m.group("cr")}',
            content)

    android = re.compile(r"(?m)^(?P<indent>[ \t]*)android\s*\{")
    match = android.search(content)
    if not match:
        raise ValueError("Generated app/build.gradle has no android { block")
    insertion = f'\n{match.group("indent")}    ndkVersion "{version}"'
    return content[:match.end()] + insertion + content[match.end():]


def set_zoom_preview_install_id(content: str) -> str:
    # The earlier preview used a disposable signer. Give this candidate its
    # own install identity while retaining the generated Java namespace.
    install_ids = {
        "zoomrewrite": "zoomrewrite.r71",
        "framecache": "framecache.r9100",
    }
    return re.sub(
        r'(?m)^([ \t]*applicationId[ \t]+")com\.xziel\.apex\.(zoomrewrite|framecache)(")',
        lambda match: f'{match[1]}com.xziel.apex.{install_ids[match[2]]}{match[3]}',
        content,
    )


def main() -> int:
    if not APP_GRADLE.is_file():
        raise SystemExit(f"Missing generated app Gradle file: {APP_GRADLE}")
    before = APP_GRADLE.read_text(encoding="utf-8")
    after = set_zoom_preview_install_id(pin_ndk_version(before))
    # This preview uses disposable signing keys. Keep installed sessions
    # accessible alongside each newly signed Vocal Tune candidate.
    branch = os.environ.get("GITHUB_HEAD_REF") or os.environ.get("GITHUB_REF_NAME")
    run_id = os.environ.get("GITHUB_RUN_ID", "")
    attempt = os.environ.get("GITHUB_RUN_ATTEMPT", "1")
    if branch == "feature/android-port-vocal-tune-ruler-wheel" and run_id.isdecimal() and attempt.isdecimal():
        after = after.replace('applicationId "com.xziel.apex.fulltest"',
                              f'applicationId "com.xziel.apex.vocaltune.r{run_id}a{attempt}"')
    if os.environ.get("APEX_STABLE_PREVIEW") == "1":
        original = 'applicationId "com.xziel.apex.fulltest"'
        stable = 'applicationId "com.xziel.apex.preview"'
        if original not in after and stable not in after:
            raise ValueError("Unexpected Android Preview application ID")
        after = after.replace(original, stable)
    elif branch == "feature/android-port-project-documents" and run_id.isdecimal() and attempt.isdecimal():
        # A newly signed QA build must install alongside the session with the unsent recording.
        after = after.replace('applicationId "com.xziel.apex.fulltest"',
                              f'applicationId "com.xziel.apex.projects.r{run_id}a{attempt}"')
    if "io.github.junkfood02.youtubedl-android:library" not in after:
        after += """
android {
    packagingOptions {
        jniLibs {
            useLegacyPackaging true
            keepDebugSymbols += ['**/lib*.zip.so']
            pickFirsts += ['**/libc++_shared.so']
        }
    }
}
dependencies {
    implementation 'io.github.junkfood02.youtubedl-android:library:0.18.1'
    implementation 'io.github.junkfood02.youtubedl-android:ffmpeg:0.18.1'
}
"""
    properties = APP_GRADLE.parent.parent / "gradle.properties"
    previous = properties.read_text() if properties.exists() else ""
    if "android.useAndroidX=true" not in previous:
        properties.write_text(previous + "\nandroid.useAndroidX=true\n")
    import subprocess
    import sys
    root = Path(__file__).resolve().parents[2]
    subprocess.run([sys.executable, str(root / "tools/link_audio/package_tools.py"), "android",
                    str(APP_GRADLE.parent / "src/main/res/raw")], check=True)
    APP_GRADLE.write_text(after, encoding="utf-8")
    assert pin_ndk_version(after) == after, "NDK pin must be idempotent"
    print(f"[APEX-ANDROID] Pinned generated app NDK to {NDK_VERSION}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
