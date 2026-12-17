#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=C MACOSX_DEPLOYMENT_TARGET=14.0
mkdir -p .build
cd .build
version=8.1.4
pkg=ffmpeg-$version
if [[ ! -f $pkg.tar.xz ]]; then
  curl -fL --retry 2 "https://ffmpeg.org/releases/$pkg.tar.xz" -o "$pkg.tar.xz.part"
  mv "$pkg.tar.xz.part" "$pkg.tar.xz"
fi
echo "8155bdaf6640bfcec206d543a152832d1737a225eb64edf7d9e4f912f0f04bac  $pkg.tar.xz" | shasum -a 256 -c -
if [[ ! -d $pkg ]]; then tar -xf "$pkg.tar.xz"; fi
cd "$pkg"
if [[ ! -f ffbuild/config.mak ]]; then
  ./configure --disable-everything --disable-autodetect --disable-doc --disable-debug \
    --disable-avfilter --disable-avdevice --disable-swscale --disable-x86asm \
    --disable-ffplay --disable-ffmpeg --enable-ffprobe --enable-securetransport \
    --enable-protocol=file,tcp,tls,rtmp,rtmps --enable-muxer=flv \
    --enable-demuxer=flv,hevc --enable-parser=hevc,aac \
    --enable-encoder=aac --enable-decoder=aac,hevc --enable-bsf=extract_extradata
fi
# FFmpeg RTMP polls the TLS connection for replies every 10 tags.
# Mirror its nonblocking flag on the underlying SecureTransport socket.
if ! grep -q 'DNx Live' libavformat/tls_securetransport.c; then
  patch -p0 < ../../nonblocking.patch
fi
if ! grep -q 'DNx Live' libavformat/rtmppkt.c; then
  patch -p0 < ../../rtmp-write.patch
fi
make -j4
