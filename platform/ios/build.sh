#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")"
mode="${1:-device}"
bundle="${APPLE_SDK_BUNDLE:-$HOME/.swiftpm/swift-sdks/darwin.artifactbundle}"
tools="${SIMBOX_SWIFT_ROOT:-$HOME/.local/share/x86sim-dev}"
case "$mode" in
device) platform=iPhoneOS; target=arm64-apple-ios17.0; kind=ios; rt=ios;;
simulator) platform=iPhoneSimulator; target=arm64-apple-ios17.0-simulator; kind=ios-simulator; rt=iossim;;
*) echo "usage: $0 device|simulator" >&2; exit 2;; esac
if ! test -s Resources/base.hlm; then tools/assets.sh; fi
sdk="$bundle/Developer/Platforms/$platform.platform/Developer/SDKs/$platform.sdk"
resources="$bundle/Developer/Toolchains/XcodeDefault.xctoolchain/usr/lib"
ld="$bundle/toolset/bin/orig/ld64.lld"
export SWIFT_DRIVER_SWIFT_FRONTEND_EXEC="$tools/swift-frontend/usr/bin/swift-frontend"
compat="$HOME/.local/share/simbox-cli/dev-ubuntu/noble/root/usr/lib/x86_64-linux-gnu"
if [[ -d "$compat" ]]; then export LD_LIBRARY_PATH="$compat${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"; fi
out="$PWD/build/$mode"; app="$out/Payload/HLInput.app"; ext="$app/PlugIns/HLKeyboard.appex"
mkdir -p "$ext"
sdkver=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["Version"])' "$sdk/SDKSettings.json")
rtfile=$(find "$resources/clang" -name "libclang_rt.$rt.a" -print -quit)
src="$PWD/../../outputs/hl-ime/src"
cc=("$tools/swift/usr/bin/clang++" -O2 -target "$target" -isysroot "$sdk" -nostdinc++ -isystem "$sdk/usr/include/c++/v1" -std=c++20 -fapplication-extension)
for file in api engine; do "${cc[@]}" -c "$src/$file.cpp" -o "$out/$file.o"; done
swift=("$tools/swift/usr/bin/swiftc" -swift-version 5 -O -resource-dir "$resources/swift" -I "$sdk/usr/lib/swift/shims" -sdk "$sdk" -target "$target" -module-cache-path "$out/cache" -parse-as-library -whole-module-optimization)
"${swift[@]}" -module-name HLInput -c App/App.swift -o "$out/app.o"
"${swift[@]}" -application-extension -module-name HLKeyboard -import-objc-header Bridge/HLIME.h -c Keyboard/Keyboard.swift -o "$out/keyboard.o"
link=("$ld" -arch arm64 -platform_version "$kind" 17.0 "$sdkver" -syslibroot "$sdk" -F"$sdk/System/Library/SubFrameworks" -L"$sdk/usr/lib/swift" -lSystem -framework UIKit -framework SwiftUI -framework Foundation -rpath /usr/lib/swift)
"${link[@]}" "$out/app.o" "$rtfile" -o "$app/HLInput"
"${link[@]}" -e _NSExtensionMain -application_extension -lc++ "$out/keyboard.o" "$out/engine.o" "$out/api.o" "$rtfile" -o "$ext/HLKeyboard"
cp Resources/{base.hlm,long.hlr,short.hlr} "$ext/"
python3 tools/package.py "$mode" "$platform" "$sdkver"
