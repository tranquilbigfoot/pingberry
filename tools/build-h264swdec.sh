#!/bin/bash
# Builds the bundled software H.264 decoder (thirdparty/h264swdec, Apache-2.0,
# from https://github.com/chemag/h264swdec) as static libraries for the BB10
# targets. Run from anywhere with the NDK environment set:
#   export QNX_HOST=C:/bbndk/ndk/host_10_3_1_12/win32/x86
#   export QNX_TARGET=C:/bbndk/ndk/target_10_3_1_995/qnx6
#   export PATH="$QNX_HOST/usr/bin:$PATH"
#   ./tools/build-h264swdec.sh
#
# Outputs:
#   thirdparty/h264swdec/libh264swdec.a       (ARM device, linked in `device`)
#   thirdparty/h264swdec/x86/libh264swdec.a   (x86 simulator, linked in `simulator`)
#
# The decoder is plain C and must NOT be compiled by qmake: the project's
# precompiled header is C++, and qmake's .c rule force-includes it (which
# fails on the Qt headers). That is why this script exists and the .c files
# are not in config.pri. The .a files are committed like the other prebuilt
# libs in libs/arm, so a fresh clone builds without running this; re-run it
# after updating the decoder sources.
set -e
cd "$(dirname "$0")/.."

SRC=thirdparty/h264swdec/source
INC=thirdparty/h264swdec/inc
AR=arm-unknown-nto-qnx8.0.0eabi-ar.exe

build() { # $1 = qcc variant, $2 = output dir
    local variant="$1" out="$2"
    mkdir -p "$out"
    rm -f "$out"/*.o
    local f o
    for f in "$SRC"/*.c; do
        case "$f" in *TestBench*) continue;; esac
        o="$out/$(basename "$f" .c).o"
        echo "CC [$variant] $f"
        qcc -Vgcc_$variant -c -O2 -fPIC -I"$INC" -I"$SRC" "$f" -o "$o"
    done
    "$AR" rcs "$out/libh264swdec.a" "$out"/*.o
    echo "built $out/libh264swdec.a"
}

# ARM device: match the app's CPU flags
build "ntoarmv7le" "thirdparty/h264swdec/obj-arm"
mv thirdparty/h264swdec/obj-arm/libh264swdec.a thirdparty/h264swdec/libh264swdec.a

# x86 simulator (best effort; the device BAR does not need it)
if build "ntox86" "thirdparty/h264swdec/x86" 2>/dev/null; then
    :
else
    echo "note: x86 simulator build of the decoder failed; the device build is fine"
    rm -rf thirdparty/h264swdec/x86
fi
