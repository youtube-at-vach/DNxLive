sdk="${DECKLINK_SDK:-../Blackmagic DeckLink SDK 14.4}/Mac/include"
arch="${DNX_ARCH:-$(uname -m)}"
ff=.build/ffmpeg-8.1.4
cflags=(-arch "$arch" -std=c++17 -mmacosx-version-min=14.0 -Wall -Wextra -O2 -I"$sdk" -idirafter "$ff" -ISources)
libs=("$ff"/{libavformat/libavformat,libavcodec/libavcodec,libswresample/libswresample,libavutil/libavutil}.a -framework CoreFoundation -framework Security -framework CoreVideo -framework CoreMedia -framework VideoToolbox)
