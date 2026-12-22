#!/bin/bash
# Usage: bash Apple/AUv3Fixture/install.sh <booted-simulator-UDID> [build-directory]
# Only uses the iPhoneSimulator SDK. Never put this app or its PlugIns in APEX.
set -euo pipefail
udid=${1:?Pass a booted iOS simulator UDID or booted}
src=$(cd "$(dirname "$0")" && pwd)
build=${2:-${RUNNER_TEMP:-${TMPDIR:-/tmp}}}
mkdir -p "$build"
root=$(mktemp -d "$build/APEX-AUv3.XXXXXX")
app="$root/AXFixture.app"
effect="$app/PlugIns/HalfGain.appex"
bundle=com.xziel.apex.fixture
mkdir -p "$effect"

python3 - "$app" "$effect" "$bundle" <<'PY'
import pathlib, plistlib, sys

app, extension, bundle = sys.argv[1:]
def emit(path, name, identifier, kind, **details):
    plist = dict(CFBundleName=name, CFBundleDisplayName=name, CFBundleExecutable=name,
                 CFBundleIdentifier=identifier, CFBundlePackageType=kind,
                 CFBundleInfoDictionaryVersion="6.0", CFBundleShortVersionString="1.0",
                 CFBundleVersion="1", CFBundleSupportedPlatforms=["iPhoneSimulator"],
                 DTPlatformName="iphonesimulator", MinimumOSVersion="15.0", UIDeviceFamily=[1, 2])
    plist.update(details)
    (pathlib.Path(path) / "Info.plist").write_bytes(plistlib.dumps(plist))

emit(app, "AXFixture", bundle, "APPL", LSRequiresIPhoneOS=True, UILaunchScreen={})
component = dict(type="aufx", subtype="AxHf", manufacturer="Xzil", version=65536,
                 name="Xziel: APEX Half Gain", description="Stereo half gain integration test",
                 sandboxSafe=True, tags=["Effects", "Dynamics"])
emit(extension, "HalfGain", bundle + ".HalfGain", "XPC!", NSExtension=dict(
    NSExtensionPointIdentifier="com.apple.AudioUnit",
    NSExtensionPrincipalClass="AXHalfGainFactory",
    NSExtensionAttributes=dict(AudioComponents=[component])))
PY

sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
compiler=(xcrun --sdk iphonesimulator clang -target "$(uname -m)-apple-ios15.0-simulator"
          -isysroot "$sdk" -O2 -fblocks -fobjc-arc -framework Foundation
          -framework UIKit -framework AudioToolbox)
"${compiler[@]}" -fapplication-extension -Wl,-e,_NSExtensionMain -framework AVFAudio \
    "$src/HalfGain.m" -o "$effect/HalfGain"
"${compiler[@]}" "$src/Container.m" -o "$app/AXFixture"
codesign --force --sign - "$effect"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"

echo "Installing the independent AUv3 container"
xcrun simctl install "$udid" "$app"
# The late-registration test must keep APEX in front with a filtered picker
# already open. Discovery must come from the live registry without another tap.
if [[ "${APEX_AUV3_LIVE_INSTALL:-0}" == 1 ]]; then
    echo "Installed without launching the container"
    exit 0
fi
echo "Checking the installed container"
data=$(xcrun simctl get_app_container "$udid" "$bundle" data)
marker="$data/tmp/ax-fixture-ready"
rm -f "$marker"
echo "Launching the AUv3 registration check"
xcrun simctl launch "$udid" "$bundle"
for ((i=0; i<240; i++)); do
    [[ -s "$marker" ]] && break
    sleep 0.25
done
xcrun simctl terminate "$udid" "$bundle" || true
if [[ ! -s "$marker" ]]; then
    echo "AUv3 registration for aufx/AxHf/Xzil was not observed on $udid." >&2
    exit 1
fi
echo "Registered simulator AUv3 $(cat "$marker") on $udid"
