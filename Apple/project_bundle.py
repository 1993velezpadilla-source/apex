"""Install APEX document types and verify the built Apple app's capabilities."""
import plistlib
import sys
from pathlib import Path


def load(path):
    with path.open("rb") as stream:
        return plistlib.load(stream)


def merge(template, documents):
    info = load(template)
    info.update(load(documents))
    # JUCE 8.0.12 emits this deprecated key even when false. Apple TN3192
    # recommends omitting it for dynamic resizing. Preserve any explicit
    # opt-out so verification below reports the conflicting configuration.
    if info.get("LSRequiresIPhoneOS") and info.get("UIRequiresFullScreen") is False:
        del info["UIRequiresFullScreen"]
    with template.open("wb") as stream:
        plistlib.dump(info, stream, sort_keys=False)


def verify_mobile_app(app, info):
    if not info.get("NSMicrophoneUsageDescription", "").strip():
        raise ValueError(f"{app}: missing microphone purpose for audio recording")
    if set(info.get("UIDeviceFamily", [])) != {1, 2}:
        raise ValueError(f"{app}: expected iPhone and iPad, found {info.get('UIDeviceFamily')}")
    if any("UIRequiresFullScreen" + suffix in info for suffix in ("", "~ipad", "~iphone")):
        raise ValueError(f"{app}: remove the deprecated UIRequiresFullScreen setting")
    if not info.get("UILaunchStoryboardName") and "UILaunchScreen" not in info:
        raise ValueError(f"{app}: missing launch screen for resizable windows")
    expected = {"UIInterfaceOrientation" + name for name in
                ("Portrait", "PortraitUpsideDown", "LandscapeLeft", "LandscapeRight")}
    # JUCE emits only the shared key when both lists are identical.
    key = "UISupportedInterfaceOrientations"
    for family in ("iphone", "ipad"):
        rotations = info.get(f"{key}~{family}", info.get(key, []))
        if set(rotations) != expected:
            raise ValueError(f"{app}: incomplete {family} rotations: {rotations}")


def locate(root, sdk, documents):
    required = load(documents)
    candidates = []
    for app in root.rglob("APEX.app"):
        info_path = app / ("Contents/Info.plist" if sdk == "macosx" else "Info.plist")
        if not info_path.is_file():
            continue
        info = load(info_path)
        if info.get("CFBundleIdentifier") != "com.xziel.apex":
            continue
        executable = (app / "Contents/MacOS" if sdk == "macosx" else app) / info["CFBundleExecutable"]
        if executable.is_file():
            candidates.append((app, info))
    if len(candidates) != 1:
        raise ValueError(f"Expected one compiled APEX bundle for {sdk}, found {[str(p) for p, _ in candidates]}")
    app, info = candidates[0]
    for key in ("CFBundleDocumentTypes", "UTExportedTypeDeclarations"):
        if not all(item in info.get(key, []) for item in required[key]):
            raise ValueError(f"{app}: incomplete {key}: {info.get(key)}")
    if sdk in ("iphonesimulator", "iphoneos"):
        verify_mobile_app(app, info)
    print(app)


if __name__ == "__main__":
    if sys.argv[1] == "merge":
        merge(Path(sys.argv[2]), Path(sys.argv[3]))
    elif sys.argv[1] == "locate":
        locate(Path(sys.argv[2]), sys.argv[3], Path(sys.argv[4]))
    else:
        sys.exit("Expected merge or locate")
