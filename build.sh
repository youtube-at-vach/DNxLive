#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=C MACOSX_DEPLOYMENT_TARGET=14.0
source flags.sh
if [[ ! -r "$sdk/DeckLinkAPI.h" || ! -r "$sdk/DeckLinkAPIDispatch.cpp" ]]; then
  echo "DeckLink SDK not found at $sdk" >&2
  echo 'Set DECKLINK_SDK to the SDK root containing Mac/include. See README.md.' >&2
  exit 1
fi
mkdir -p .build
source swift-env.sh
if [[ ! -e "$ff/libavformat/libavformat.a" || deps.sh -nt "$ff/libavformat/libavformat.a" || nonblocking.patch -nt "$ff/libavformat/libavformat.a" || rtmp-write.patch -nt "$ff/libavformat/libavformat.a" ]]; then
  ./deps.sh
fi
dest="DNx Live.app/Contents"
mkdir -p "$dest/MacOS" "$dest/Resources"
cp Info.plist "$dest/"
cp -R Resources/*.lproj "$dest/Resources/"
cp LICENSE THIRD_PARTY.md "$dest/Resources/"
cp "$ff/COPYING.LGPLv2.1" "$dest/Resources/FFmpeg-LGPL.txt"
if [[ -e Live.icns ]]; then cp Live.icns "$dest/Resources/"; fi
clang++ "${cflags[@]}" -c "$sdk/DeckLinkAPIDispatch.cpp" -o .build/Dispatch.o
clang++ "${cflags[@]}" -c Sources/Engine.cpp -o .build/Engine.o
swiftc "${swiftflags[@]}" -swift-version 5 -parse-as-library -O \
    -import-objc-header Sources/Engine.h Sources/*.swift .build/Engine.o .build/Dispatch.o \
    "${libs[@]}" -lc++ -o "$dest/MacOS/DNxLive"
codesign --force --sign - "DNx Live.app"
codesign --verify --strict "DNx Live.app"
