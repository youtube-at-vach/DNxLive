# Third-party software

The [MIT license](LICENSE) covers the original DNx Live code, icon, tests and documentation. The third-party components below have their own terms. This repository distributes source and build instructions. It does not include an application binary.

## Blackmagic Design

Download the [DeckLink SDK](https://www.blackmagicdesign.com/desktopvideo_sdk) directly from Blackmagic Design. The build uses the headers and DeckLinkAPIDispatch.cpp from Mac/include in the local SDK. The SDK, its samples, documentation and the Desktop Video driver are separate from this repository. See the [DeckLink SDK agreement](https://www.blackmagicdesign.com/EULA/DeckLinkSDK) and the notices in your SDK files.

## FFmpeg

DNx Live statically links libraries from [FFmpeg](https://ffmpeg.org/), configured under the [GNU Lesser General Public License, version 2.1 or later](Licenses/LGPL-2.1.txt). The build downloads [FFmpeg 8.1.4 source](https://ffmpeg.org/releases/ffmpeg-8.1.4.tar.xz), verifies its SHA-256 digest and applies two changes to libavformat. Both patch files are distributed under LGPL-2.1-or-later, including their upstream context.

| Patch | Upstream file and credit | Modification |
| --- | --- | --- |
| [nonblocking.patch](nonblocking.patch) | tls_securetransport.c, © 2015 rcombs | Pass the nonblocking flag through to the TCP socket when reading TLS. |
| [rtmp-write.patch](rtmp-write.patch) | rtmppkt.c, © 2009 Konstantin Shishkov | Group small writes into blocks of up to 16 KiB per RTMP message. |

Patch changes © 2026 youtube-at-vach. See [deps.sh](deps.sh) for the build configuration. To relink against a modified copy, edit the extracted sources under `.build/ffmpeg-8.1.4`, run `make -C .build/ffmpeg-8.1.4` and then `./build.sh`. Before distributing binaries, review the applicable licenses and [FFmpeg’s guidance](https://ffmpeg.org/legal.html).

DNx Live is an independent project. The product names mentioned here belong to their respective owners.
