#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")"
export LC_ALL=C MACOSX_DEPLOYMENT_TARGET=14.0
device=0
burst=0
for option in "$@"; do
  case "$option" in
    --device) device=1 ;;
    --burst) burst=1 ;;
    *) echo "Usage: ./test.sh [--burst] [--device]" >&2; exit 2 ;;
  esac
done
./build.sh
source flags.sh
source swift-env.sh
python3 Tests/localization.py
swiftc "${swiftflags[@]}" Sources/KeyStore.swift Tests/storage.swift -o .build/storage
.build/storage
swiftc "${swiftflags[@]}" Sources/Monitor.swift Tests/monitor-checks.swift -o .build/monitor
.build/monitor
clang++ "${cflags[@]}" Tests/signal.cpp "${libs[@]}" -o .build/signal
.build/signal
clang++ "${cflags[@]}" Tests/input-access.cpp "${libs[@]}" -o .build/input-access
.build/input-access
clang++ "${cflags[@]}" Tests/send-buffer.cpp "${libs[@]}" -o .build/send-buffer
.build/send-buffer
clang++ "${cflags[@]}" Tests/audio-switch.cpp "${libs[@]}" -o .build/audio-switch
.build/audio-switch .build/synthetic.flv
"$ff/ffprobe" -v error -count_frames -show_entries stream=codec_name,nb_read_frames -of csv=p=0 .build/synthetic.flv
clang++ "${cflags[@]}" Tests/transport.cpp "${libs[@]}" -o .build/transport
python3 Tests/transport.py
clang++ "${cflags[@]}" Tests/replay.cpp "${libs[@]}" -o .build/replay
clang++ "${cflags[@]}" Tests/check.cpp .build/{Engine,Dispatch}.o "${libs[@]}" -o .build/check
if (( device )); then .build/check; fi
if (( burst )); then
    clang++ "${cflags[@]}" Tests/burst.cpp "${libs[@]}" -o .build/burst
    .build/burst
fi
