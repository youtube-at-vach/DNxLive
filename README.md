# DNx Live

[Download for Mac](https://github.com/youtube-at-vach/DNxLive/releases/latest) · [日本語の説明はこちら](README.ja.md) · [Build](#build-on-macos) · [OBS over SDI](#stream-an-obs-scene-over-sdi) · [Troubleshooting](#troubleshooting)

**Stream to YouTube Live with the H.265 hardware encoder in an Avid Artist DNxIQ.** DNx Live is a small macOS app for a camera, a switcher or an OBS program feed. The DNxIQ encodes 10-bit HEVC. The Mac encodes stereo AAC and sends both over RTMPS without re-encoding the video.

![DNx Live showing a test pattern, video and audio inputs, bitrate history and send buffer](Docs/images/live-en.png)

*Illustrative dashboard with synthetic data.* [View a buffer warning](Docs/images/warn-en.png) · [View a session report](Docs/images/report-en.png)

## What you need

- An **Avid Artist DNxIQ** with its hardware encoder available in Desktop Video. The app selects the first device whose model name contains `DNxIQ`.
- macOS 14 Sonoma or later on Intel or Apple silicon, with a [Desktop Video driver](https://www.blackmagicdesign.com/support/family/capture-and-playback) that supports your device and OS.
- A progressive HDMI or SDI input supported by the device’s H.265 encoder. OBS is optional.

Hardware testing used an Intel Mac, macOS Sonoma 14.8.9 and Desktop Video 14.5. Capture with DNxIQ on Apple silicon, other DeckLink models and 4K full-duplex loopback remain unverified.

## Install the Universal app

1. Open [Releases](https://github.com/youtube-at-vach/DNxLive/releases/latest) and download the file ending in **macOS-Universal.zip**. One app runs natively on both CPU families. No SDK or developer tools are needed to run it.
2. Extract the ZIP and drag **DNx Live.app** to Applications. The release also provides SHA-256 checksums. Verify the ZIP in Terminal with `shasum -a 256` followed by a space and the path to the ZIP.
3. The app is **ad hoc signed and has not been notarized by Apple**. If macOS cannot verify the developer, check the source and checksum before deciding whether to open it. See [Apple’s instructions](https://support.apple.com/en-us/102445). Do not override a malware or damage warning.
4. Connect the DNxIQ and start with the **10-Second Test**. Keep your key private.

The optional **Relink.zip** includes the [FFmpeg](https://ffmpeg.org/) 8.1.4 source archive, patches, app sources and bridge objects. The app uses FFmpeg under [LGPL 2.1 or later](Licenses/LGPL-2.1.txt). See [relink instructions](THIRD_PARTY.md#replacing-ffmpeg-in-a-release).

## Build on macOS

For a source build, download the [DeckLink SDK](https://www.blackmagicdesign.com/desktopvideo_sdk) separately. The SDK link points to the latest release. For this build, look for **Desktop Video 14.4 SDK** in Blackmagic Design’s Support Center. Install the command line tools with `xcode-select --install` if needed. The release was built with Swift 6.0.3.

```sh
git clone https://github.com/youtube-at-vach/DNxLive.git
cd DNxLive
export DECKLINK_SDK="$HOME/Downloads/Blackmagic DeckLink SDK 14.4"
./build.sh
open "DNx Live.app"
```

Set `DECKLINK_SDK` to the extracted folder containing `Mac/include/DeckLinkAPI.h`. If you place `Blackmagic DeckLink SDK 14.4` next to the cloned `DNxLive` directory, you can omit the export.

The first build downloads FFmpeg 8.1.4, checks its SHA-256 digest, applies [two patches](THIRD_PARTY.md) and builds the required libraries in `.build/`. The app is ad hoc signed locally. Launching it checks device status and loads any saved key. Capture and streaming require separate actions.

**Language** follows your macOS language preferences. To choose English or Japanese for this app, use System Settings → General → Language & Region → Applications, add DNx Live and reopen it. English is the fallback.

## Try it locally, then stream

1. Select the video and audio inputs on the DNxIQ. Stop any other app capturing the same input. Click **Rescan** and check the port, format and audio source.
2. Set the target bitrate while idle. Use **Start Preview** for continuous monitoring or **10-Second Test** for a short check. Both work without a key, keep media in memory and send nothing over the network.
3. Check the picture, stereo meters, frame rate and actual video bitrate. For a first test in [YouTube Studio](https://studio.youtube.com/), select **Private** and turn off auto-start.
4. Paste only the stream key, click **Stream to YouTube…** and confirm. **Auto-start may publish immediately.** Check reception and visibility in Studio.
5. Click **Stop Streaming** and verify that the broadcast has ended in Studio. Manual stop discards any unsent data.

### Stream an OBS scene over SDI

`OBS program → DeckLink Output → DNxIQ SDI OUT → physical cable → DNxIQ SDI IN → hardware HEVC → DNx Live → YouTube`

1. Start with **1080p30**, single-link SDI and device pass-through disabled. Connect SDI OUT to SDI IN on the same DNxIQ.
2. Release any OBS capture source using that input. Start **DeckLink Output** in OBS first.
3. Select **SDI** input and **Embedded** audio on the DNxIQ for the OBS mix. Click **Rescan** in DNx Live, then try the local preview.
4. Stop DNx Live before stopping OBS output.

This setup uses the physical input and requires full duplex. The app allows simultaneous playback only with SDI selected. A 1080p30 SDI loop has been used successfully for YouTube streaming. HDMI self-looping produced intermittent picture corruption in testing.

## Read the dashboard

| Indicator | What to watch |
| --- | --- |
| **Video / Sent** | The solid line shows HEVC bitrate. The dashed blue line includes audio and container data written to RTMPS. Hover to compare values over 60 seconds. Confirm delivery in Studio. |
| **Send buffer** | A brief rise can drain when bandwidth recovers. Orange starts at 2 seconds or 50% full. The session stops at 15 seconds or 96 MiB, whichever comes first. A network error or timeout may stop it earlier. |
| **Audio input** | Stereo input peaks in dBFS with a two-second hold. “Silence added” measures missing audio filled by the app. A quiet signal can still have valid packets. |
| **Preview** | Shows encoded video before upload. Turn it off or minimize the window to reduce local CPU work. Audio monitoring is visual only. |
| **Report** | Copy a snapshot of the session without the key or destination URL. The results stay available until the next start or rescan. |

## Troubleshooting

- **Bitrate above target** — The 3–50 Mbps setting is a hardware target. In repeated tests with the same input and a 10 Mbps target, some starts produced about 25 Mbps. Starting a stream reopens capture after preview. Check the actual rate again and leave upload headroom. A local test cannot measure upload speed.
- **Input in use** — Close the capture session in Media Express or OBS. Check the selected port and click **Rescan**. DNx Live leaves the hardware routing alone.
- **Input interrupted** — Restore the original format within 20 seconds. Even 1080p29.97 and 1080p30 count as different modes. Video pauses during recovery and audio gaps are filled with silence. There is no automatic network reconnect.
- **Format limits** — Use supported 720p, 1080p or UHD 2160p modes up to 60 fps. Output is 10-bit H.265 with stereo AAC-LC at 44.1 kHz and 128 kbps. The app does not scale, deinterlace, convert HDR or record to disk.

## Stream keys

**Save on Mac** is optional. The key is stored in plain text at `~/Library/Application Support/DNx Live/stream.key` (directory `0700`, file `0600`). Other processes running as your user can read it. **Delete** removes the file. Clearing the field only clears the current entry. Never include a real key in a bug report.

## Development and licensing

Run `./release.sh` from a clean Git checkout to build both architectures and package the Universal app, relink kit and checksums locally. The script prints the output directory and does not upload anything.

`./test.sh` builds the app and runs synthetic tests, including a local RTMPS receiver on `127.0.0.1`. Tests also need Python 3 and OpenSSL with `req -addext` support. Use `--burst` to simulate a bitrate spike or `--device` for a read-only check that requires a connected DNxIQ with a usable input.

Original DNx Live code and assets are under the [MIT License](LICENSE). See [third-party notices](THIRD_PARTY.md) for FFmpeg, its patches and the separate DeckLink SDK. This is an independent project.
