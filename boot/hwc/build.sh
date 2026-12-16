#!/bin/sh
# Build work/hwc/mirror for arm64 Android (bionic) with the Android SDK NDK.
# On Windows run from Git Bash:   sh build.sh
# On Linux (NDK installed elsewhere): NDK=/path/to/ndk sh build.sh
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
if [ -z "$NDK" ]; then
  for d in \
    "/c/Users/sakur/AppData/Local/Android/Sdk/ndk/29.0.14206865" \
    "$LOCALAPPDATA/Android/Sdk/ndk/29.0.14206865" \
    "/c/Android/Sdk/ndk/29.0.14206865" \
    "$HOME/Android/Sdk/ndk/29.0.14206865"; do
    if [ -d "$d" ]; then NDK="$d"; break; fi
  done
fi
if [ -z "$NDK" ] || [ ! -d "$NDK" ]; then echo "NDK not found; set NDK=/path/to/ndk" >&2; exit 1; fi
TRIPLE="${TRIPLE:-aarch64-linux-android29}"
BIN="$NDK/toolchains/llvm/prebuilt"
if [ -d "$BIN/windows-x86_64" ]; then PRE="$BIN/windows-x86_64/bin"; EXT=".cmd";
elif [ -d "$BIN/linux-x86_64" ]; then PRE="$BIN/linux-x86_64/bin"; EXT=""; else echo "unknown NDK host prebuilt" >&2; exit 1; fi
CC="$PRE/$TRIPLE-clang$EXT"
echo "CC=$CC"
"$CC" -O2 -Wall -Wextra -fPIE -pie "$HERE/mirror.c" -o "$HERE/mirror"
ls -l "$HERE/mirror"
