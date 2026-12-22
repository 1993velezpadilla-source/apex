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
live=${APEX_AUV3_LIVE_INSTALL:-0}
bundle=com.xziel.apex.fixture
editor=1
if [[ "$live" == 1 ]]; then
    bundle=org.example.ridgetest.fixture
    editor=0
fi
mkdir -p "$effect"

python3 - "$app" "$effect" "$bundle" "$editor" <<'PY'
import pathlib, plistlib, sys

app, extension, bundle, editor = sys.argv[1:]
def emit(path, name, identifier, kind, **details):
    plist = dict(CFBundleName=name, CFBundleDisplayName=name, CFBundleExecutable=name,
                 CFBundleIdentifier=identifier, CFBundlePackageType=kind,
                 CFBundleInfoDictionaryVersion="6.0", CFBundleShortVersionString="1.0",
                 CFBundleVersion="1", CFBundleSupportedPlatforms=["iPhoneSimulator"],
                 DTPlatformName="iphonesimulator", MinimumOSVersion="15.0", UIDeviceFamily=[1, 2])
    plist.update(details)
    (pathlib.Path(path) / "Info.plist").write_bytes(plistlib.dumps(plist))

emit(app, "AXFixture", bundle, "APPL", LSRequiresIPhoneOS=True, UILaunchScreen={})
# Same DSP, independent component metadata. Neither vendor is special to the host.
if editor == "1":
    component = dict(type="aufx", subtype="AxHf", manufacturer="Xzil", name="Xziel: APEX Half Gain")
else:
    component = dict(type="aumf", subtype="RgMu", manufacturer="RdgT", name="Ridge Test: Stereo Music Gain")
component.update(version=65536, description="Stereo half gain integration test",
                 sandboxSafe=True, tags=["Effects", "Dynamics"])
emit(extension, "HalfGain", bundle + ".HalfGain", "XPC!", NSExtension=dict(
    NSExtensionPointIdentifier="com.apple.AudioUnit-UI" if editor == "1" else "com.apple.AudioUnit",
    NSExtensionPrincipalClass="AXHalfGainFactory",
    NSExtensionAttributes=dict(AudioComponents=[component])))
PY

sdk=$(xcrun --sdk iphonesimulator --show-sdk-path)
compiler=(xcrun --sdk iphonesimulator clang -target "$(uname -m)-apple-ios15.0-simulator"
          -isysroot "$sdk" -O2 -fblocks -fobjc-arc -framework Foundation
          -framework UIKit -framework AudioToolbox)
"${compiler[@]}" -fapplication-extension -Wl,-e,_NSExtensionMain -framework AVFAudio \
    -framework CoreAudioKit -DAX_FIXTURE_UI="$editor" \
    "$src/HalfGain.m" -o "$effect/HalfGain"
"${compiler[@]}" "$src/Container.m" -o "$app/AXFixture"
codesign --force --sign - "$effect"
codesign --force --sign - "$app"
codesign --verify --deep --strict "$app"

echo "Installing the independent AUv3 container"
xcrun simctl install "$udid" "$app"
# The late-registration test must keep APEX in front with a filtered picker
# already open. Discovery must come from the live registry without another tap.
if [[ "$live" == 1 ]]; then
    echo "Installed aumf/RgMu/RdgT without launching the container"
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
