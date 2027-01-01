#!/bin/bash
# Build the release disk image, submit to Apple, and verify its stapled ticket.
set -euo pipefail
cd "$(dirname "$0")/.."
build=${1:-build/rc}
profile=${2:-voicecontrol-notary}
app="$build/voice-control-app_artefacts/Release/Voice Control.app"
media=build/media
version=$(/usr/libexec/PlistBuddy -c 'Print :CFBundleShortVersionString' "$app/Contents/Info.plist")
architecture=$(lipo -archs "$app/Contents/MacOS/Voice Control")
name="Voice-Control-$version-$architecture"
mkdir -p dist
dmg="$PWD/dist/$name.dmg"
[[ ! -e "$dmg" ]] || { echo "$dmg already exists"; exit 1; }
stage=$(mktemp -d "$PWD/$build/package.XXXXXX")
ditto "$app" "$stage/Voice Control.app"
app="$stage/Voice Control.app"
helper="$app/Contents/Resources/ffmpeg"
scripts/check-media.sh "$helper"
cmp "$helper" "$media/ffmpeg"
[[ "$(lipo -archs "$helper")" == "$architecture" ]]
[[ -s "$app/Contents/Resources/notices/Rust-dependencies.txt" ]]
cp "$media/media-source.tar.gz" "$stage/"
cp docs/third-party.md "$stage/"
chmod 644 "$app/Contents/Resources/notices/build-media.sh"
ln -s /Applications "$stage/Applications"
identity=$(security find-identity -v -p codesigning | awk '/Developer ID Application/ && /2SBVUZX3N7/ {if (!found++) print $2}')
[[ -n "$identity" ]] || { echo "Missing Developer ID Application identity"; exit 1; }
for item in "$helper" "$app"; do
    codesign --force --timestamp --options runtime --sign "$identity" "$item"
done
codesign --verify --deep --strict --verbose=2 "$app"
ctest --test-dir "$build" --output-on-failure --no-tests=error
"$build/vc-export-tests" "$helper" "$PWD/tests/fixture.webm"
hdiutil create -volname "Voice Control" -srcfolder "$stage" -format UDZO "$dmg"
codesign --timestamp --sign "$identity" "$dmg"
hdiutil verify "$dmg"
xcrun notarytool submit "$dmg" --keychain-profile "$profile" --wait
xcrun stapler staple "$dmg"
xcrun stapler validate "$dmg"
spctl --assess --type open --context context:primary-signature --verbose=4 "$dmg"
shasum -a 256 "$dmg"
