#!/bin/bash
set -euo pipefail

build_dir=$(cd "$(dirname "$0")" && pwd -P)
root=$(cd "$build_dir/../.." && pwd -P)
release="$root/out/Release"
output="$release/Telegram.dmg"
identity=-
volname=Telegram
skip_build=false

usage() {
    echo "Usage: $0 [--output FILE.dmg] [--identity NAME|-] [--volname NAME] [--skip-build]"
}

while (( $# )); do
    case "$1" in
        --output) output=${2:?Missing output path}; shift 2 ;;
        --identity) identity=${2:?Missing signing identity}; shift 2 ;;
        --volname) volname=${2:?Missing volume name}; shift 2 ;;
        --skip-build) skip_build=true; shift ;;
        -h|--help) usage; exit ;;
        *) usage >&2; exit 2 ;;
    esac
done

if [[ -z ${DEVELOPER_DIR:-} && -d /Applications/Xcode.app/Contents/Developer ]]; then
    export DEVELOPER_DIR=/Applications/Xcode.app/Contents/Developer
fi

if ! "$skip_build"; then
    cmake --build "$root/out" --config Release --target Telegram
fi

stage=$(mktemp -d)
trap 'rm -rf "$stage"' EXIT
app="$stage/Telegram.app"
ditto "$release/Telegram.app" "$app"

# CMake strips TelegramWidgetHelper before pinning its signed identity.
for binary in "$app"/Contents/{MacOS,Helpers}/* "$app/Contents/Frameworks/Updater"; do
    if [[ -f "$binary" && ! -L "$binary" && -x "$binary" && ${binary##*/} != TelegramWidgetHelper ]]; then
        strip "$binary"
    fi
done

sign=(python3 "$build_dir/sign_mac.py" --identity "$identity")
if [[ "$identity" != - ]]; then
    sign+=(--entitlements "$root/Telegram/Telegram/Telegram.entitlements" --runtime --timestamp)
fi
"${sign[@]}" "$app"

ln -s /Applications "$stage/Applications"
mkdir -p "$(dirname "$output")"
hdiutil create -volname "$volname" -srcfolder "$stage" -ov -format UDZO "$output"
