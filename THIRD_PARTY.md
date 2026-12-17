# Third-party software

The [MIT license](LICENSE) covers the original DNx Live code, icon, tests and documentation. The third-party components below have their own terms. Each binary [release](https://github.com/youtube-at-vach/DNxLive/releases) includes a matching source and relink kit as a separate download.

## Blackmagic Design

The build uses headers and DeckLinkAPIDispatch.cpp from Mac/include in the local [DeckLink SDK](https://www.blackmagicdesign.com/desktopvideo_sdk). Compiled dispatch code is part of the application and its bridge objects. See the [Blackmagic Design notices](Licenses/DeckLink.txt) and the [DeckLink SDK agreement](https://www.blackmagicdesign.com/EULA/DeckLinkSDK). Obtain the SDK and Desktop Video driver separately from Blackmagic Design. Neither the SDK sources, samples and manuals nor the driver are bundled.

## FFmpeg

DNx Live statically links libraries from [FFmpeg](https://ffmpeg.org/), configured under the [GNU Lesser General Public License, version 2.1 or later](Licenses/LGPL-2.1.txt). The build downloads [FFmpeg 8.1.4 source](https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz), verifies its SHA-256 digest and applies two changes to libavformat. Both patch files are distributed under LGPL-2.1-or-later, including their upstream context.

| Patch | Upstream file and credit | Modification |
| --- | --- | --- |
| [nonblocking.patch](nonblocking.patch) | tls_securetransport.c, © 2015 rcombs | Pass the nonblocking flag through to the TCP socket when reading TLS. |
| [rtmp-write.patch](rtmp-write.patch) | rtmppkt.c, © 2009 Konstantin Shishkov | Group small writes into blocks of up to 16 KiB per RTMP message. |

Patch changes © 2026 youtube-at-vach. See [FFmpeg’s guidance](https://ffmpeg.org/legal.html) and [deps.sh](deps.sh) for the exact configuration.

### Replacing FFmpeg in a release

Use the **Relink.zip** asset from the same release. It contains the complete DNx Live sources, the original FFmpeg source archive, both patches and a compiled C++ bridge for each CPU. You may modify the app for personal use and reverse engineer it to debug those modifications.

1. Extract the kit on a Mac with Command Line Tools for Xcode. In Terminal, change into the extracted directory. A separate DeckLink SDK is unnecessary for this procedure.
2. Run `./deps.sh` to unpack, patch and build the included FFmpeg sources for the current CPU. Change files under `.build/ffmpeg-8.1.4` as desired.
3. Run `make -C .build/ffmpeg-8.1.4` and `./build.sh --relink`. The script links the Swift sources, the matching bridge object and the rebuilt static libraries, then signs the resulting local app ad hoc.

To target the other CPU, start in a fresh copy of the kit and set `export DNX_ARCH=arm64` or `export DNX_ARCH=x86_64` before step 2. To rebuild the C++ bridge itself, install the SDK and use the normal source build in the README.

DNx Live is an independent project. The product names mentioned here belong to their respective owners.
