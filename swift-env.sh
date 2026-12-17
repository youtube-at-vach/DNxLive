# Some Command Line Tools upgrades leave a second SwiftBridging definition.
# Hide only that redundant file from this build, leaving the toolchain unchanged.
swiftflags=(-target "${DNX_ARCH:-$(uname -m)}-apple-macosx14.0")
inc="$(xcode-select -p)/usr/include/swift"
if [[ -f "$inc/bridging.modulemap" && -f "$inc/module.modulemap" ]] && grep -q 'module SwiftBridging' "$inc/module.modulemap"; then
  : > .build/empty-map
  echo "{\"version\":0,\"roots\":[{\"type\":\"file\",\"name\":\"$inc/module.modulemap\",\"external-contents\":\"$PWD/.build/empty-map\"}]}" > .build/overlay.json
  swiftflags+=(-vfsoverlay "$PWD/.build/overlay.json" -Xcc -ivfsoverlay -Xcc "$PWD/.build/overlay.json")
fi
