#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=C MACOSX_DEPLOYMENT_TARGET=14.0
source flags.sh
if [[ $# -gt 1 || ($# -eq 1 && ${1:-} != --relink) ]]; then
  echo "Usage: ./build.sh [--relink]" >&2
  exit 2
fi
if [[ "${1:-}" == --relink ]]; then
  bridge="Relink/Bridge-$arch.o"
  if [[ ! -r "$bridge" ]]; then
    echo "Missing $bridge. Use the matching relink kit from GitHub Releases." >&2
    exit 1
  fi
elif [[ ! -r "$sdk/DeckLinkAPI.h" || ! -r "$sdk/DeckLinkAPIDispatch.cpp" ]]; then
  echo "DeckLink SDK not found at $sdk" >&2
  echo 'Set DECKLINK_SDK to the SDK root containing Mac/include. See README.md.' >&2
  exit 1
fi
mkdir -p .build
source swift-env.sh
if [[ ! -e "$ff/libavformat/libavformat.a" || deps.sh -nt "$ff/libavformat/libavformat.a" || nonblocking.patch -nt "$ff/libavformat/libavformat.a" || rtmp-write.patch -nt "$ff/libavformat/libavformat.a" ]]; then
  ./deps.sh
fi
if ! lipo "$ff/libavformat/libavformat.a" -verify_arch "$arch"; then
  echo "FFmpeg was built for a different architecture. Use a fresh source directory." >&2
  exit 1
fi
dest="DNx Live.app/Contents"
mkdir -p "$dest/MacOS" "$dest/Resources"
cp Info.plist "$dest/"
cp -R Resources/*.lproj "$dest/Resources/"
cp -R Licenses "$dest/Resources/"
cp LICENSE THIRD_PARTY.md "$dest/Resources/"
cp "$ff/COPYING.LGPLv2.1" "$dest/Resources/FFmpeg-LGPL.txt"
if [[ -e Live.icns ]]; then cp Live.icns "$dest/Resources/"; fi
if [[ "${1:-}" != --relink ]]; then
  clang++ "${cflags[@]}" -c "$sdk/DeckLinkAPIDispatch.cpp" -o .build/Dispatch.o
  clang++ "${cflags[@]}" -c Sources/Engine.cpp -o .build/Engine.o
  # Ship this combined object with the source kit so FFmpeg can be
  # replaced and the app relinked without a separate DeckLink SDK.
  bridge=".build/Bridge-$arch.o"
  clang++ -arch "$arch" -r -nostdlib -Wl,-keep_private_externs .build/Engine.o .build/Dispatch.o -o "$bridge"
fi
swiftc "${swiftflags[@]}" -swift-version 5 -parse-as-library -O \
    -import-objc-header Sources/Engine.h Sources/*.swift "$bridge" \
    "${libs[@]}" -lc++ -o "$dest/MacOS/DNxLive"
codesign --force --sign - "DNx Live.app"
codesign --verify --strict "DNx Live.app"
