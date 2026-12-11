#!/usr/bin/env python3
"""Add Google's documented Central mirror to generated Gradle repositories.

Preserve google(), mavenCentral(), dependency coordinates and all build gates.
Only generated AndroidFull/build.gradle is modified.
https://docs.cloud.google.com/docs/buildpacks/java#google_cloud_hosted_maven_central_mirror
"""
from pathlib import Path
import re

MIRROR = "https://maven-central.storage-download.googleapis.com/maven2/"


def add_central_mirror(content: str) -> str:
    if MIRROR in content:
        return content
    pattern = re.compile(r"(?m)^(?P<indent>[ \t]*)mavenCentral\(\)[ \t]*$")
    if not pattern.search(content):
        raise ValueError("Generated Gradle file has no Maven Central repository")
    return pattern.sub(lambda m: m.group("indent") + 'maven { url "' + MIRROR
                       + '" }\n' + m.group(0), content)


if __name__ == "__main__":
    path = (Path(__file__).resolve().parents[2] / "My DAW/DAW_Core"
            / "Builds/AndroidFull/build.gradle")
    content = add_central_mirror(path.read_text())
    assert add_central_mirror(content) == content
    path.write_text(content)
    print("[APEX-ANDROID] Central mirror configured; original repositories retained")
