#!/bin/bash
# Build a Universal app and an offline relink kit. Does not publish anything.
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=C COPYFILE_DISABLE=1
if ! git diff --quiet HEAD --; then
  echo "This script packages HEAD. Commit the changes to be released first." >&2
  exit 1
fi
DECKLINK_SDK="$(cd "${DECKLINK_SDK:-../Blackmagic DeckLink SDK 14.4}" && pwd)"
export DECKLINK_SDK
version="$(plutil -extract CFBundleShortVersionString raw Info.plist)"
[[ "$version" =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]]
base="DNxLive-$version"
kit="$base-Relink"
mkdir -p .build
work="$(mktemp -d "$PWD/.build/release.XXXXXX")"
echo "Building $(git rev-parse --short HEAD) in $work"
mkdir "$work/$kit" "$work/dist"
git archive HEAD | tar -x -C "$work/$kit"

# Never package the development app, local logs, or the SDK source tree.
archive=ffmpeg-8.1.4.tar.xz
for cpu in x86_64 arm64; do
  cp -R "$work/$kit" "$work/$cpu"
  mkdir "$work/$cpu/.build"
  if [[ -f ".build/$archive" ]]; then
    cp ".build/$archive" "$work/$cpu/.build/"
  elif [[ -f "$work/x86_64/.build/$archive" ]]; then
    cp "$work/x86_64/.build/$archive" "$work/$cpu/.build/"
  fi
  (cd "$work/$cpu" && DNX_ARCH="$cpu" ./build.sh)
  grep -q '^#define FFMPEG_LICENSE "LGPL version 2.1 or later"' "$work/$cpu/.build/ffmpeg-8.1.4/config.h"
done

cd "$work"
app="DNx Live.app"
exe="$app/Contents/MacOS/DNxLive"
cp -R "x86_64/$app" .
lipo -create "x86_64/$exe" "arm64/$exe" -output "$exe"
lipo "$exe" -verify_arch arm64 x86_64
codesign --force --sign - "$app"
codesign --verify --strict --all-architectures "$app"

mkdir "$kit/Relink"
cp "x86_64/.build/$archive" "$kit/Relink/"
for cpu in x86_64 arm64; do
  cp "$cpu/.build/Bridge-$cpu.o" "$kit/Relink/"
done
if grep -aqE '/Users/|/private/var/folders/' "$exe" "$kit"/Relink/*.o; then
  echo "Build paths found in release files" >&2
  exit 1
fi

zip -q -X -r "dist/$base-macOS-Universal.zip" "$app"
zip -q -X -r "dist/$kit.zip" "$kit"
cd dist
shasum -a 256 *.zip > SHA256SUMS.txt
shasum -a 256 -c SHA256SUMS.txt
echo "Release files in $PWD"
