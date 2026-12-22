#!/bin/bash
set -e
export PROJECT_DIR="$1"
export CODESIGNING_FOLDER_PATH="$2"
if [[ "$PLATFORM_NAME" == iphoneos && "${CODE_SIGNING_ALLOWED:-}" == YES && -n "${DEVELOPMENT_TEAM:-}" ]]; then
    if [[ -z "${EXPANDED_CODE_SIGN_IDENTITY:-}" || "$EXPANDED_CODE_SIGN_IDENTITY" == "-" ]]; then
        echo "Xcode did not provide an Apple signing identity for the embedded frameworks." >&2
        exit 1
    fi
fi
export EXPANDED_CODE_SIGN_IDENTITY="${EXPANDED_CODE_SIGN_IDENTITY:--}"
source "$PROJECT_DIR/Python.xcframework/build/utils.sh"
install_python Python.xcframework
mkdir -p "$CODESIGNING_FOLDER_PATH/Frameworks"
if [[ "$PLATFORM_NAME" == iphonesimulator ]]; then
    slice=ios-arm64_x86_64-simulator
else
    slice=ios-arm64
fi
rsync -a "$PROJECT_DIR/Python.xcframework/$slice/Python.framework/" "$CODESIGNING_FOLDER_PATH/Frameworks/Python.framework/"
# Python ships both its runtime and native extension frameworks. A development
# IPA must not mix a real app signature and ad hoc nested signatures. Keep
# the AU host entitlement and provisioning profile on APEX.app only.
for binary in "$CODESIGNING_FOLDER_PATH"/Frameworks/*.{framework,dylib}; do
    [[ -e "$binary" ]] || continue
    /usr/bin/codesign --force --sign "$EXPANDED_CODE_SIGN_IDENTITY" --timestamp=none "$binary"
done
rsync -a "$PROJECT_DIR/LinkPackages/" "$CODESIGNING_FOLDER_PATH/LinkPackages/"
