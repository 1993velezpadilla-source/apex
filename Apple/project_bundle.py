"""Install and verify APEX's document types in Apple application bundles."""
import plistlib
import sys
from pathlib import Path


def load(path):
    with path.open("rb") as stream:
        return plistlib.load(stream)


def merge(template, documents):
    info = load(template)
    info.update(load(documents))
    with template.open("wb") as stream:
        plistlib.dump(info, stream, sort_keys=False)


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
    if sdk == "iphonesimulator" and set(info.get("UIDeviceFamily", [])) != {1, 2}:
        raise ValueError(f"{app}: expected iPhone and iPad, found {info.get('UIDeviceFamily')}")
    print(app)


if __name__ == "__main__":
    if sys.argv[1] == "merge":
        merge(Path(sys.argv[2]), Path(sys.argv[3]))
    elif sys.argv[1] == "locate":
        locate(Path(sys.argv[2]), sys.argv[3], Path(sys.argv[4]))
    else:
        sys.exit("Expected merge or locate")
