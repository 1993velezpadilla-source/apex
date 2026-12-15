#!/bin/bash
set -e
export PROJECT_DIR="$1"
export CODESIGNING_FOLDER_PATH="$2"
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
if [[ -n "$EXPANDED_CODE_SIGN_IDENTITY" ]]; then
    /usr/bin/codesign --force --sign "$EXPANDED_CODE_SIGN_IDENTITY" "$CODESIGNING_FOLDER_PATH/Frameworks/Python.framework"
fi
rsync -a "$PROJECT_DIR/LinkPackages/" "$CODESIGNING_FOLDER_PATH/LinkPackages/"
