#!/bin/bash
# Builds libvpx's VP8 decoder for the phone and the simulator, on Linux with Docker:
#   bash tools/build-vpx.sh
# The result, thirdparty/vpx, is in git, so this is only needed for another version.
set -euo pipefail
cd "$(dirname "$0")/.."
VERSION=v1.16.0 COMMIT=1024874c5919305883187e2953de8fcb4c3d7fa6
IMAGE=${BB10_NDK_IMAGE:-yamsergey/bb10-ndk:0.6}
WORK=$(mktemp -d); trap 'rm -rf "$WORK"' EXIT
git clone -q --depth 1 -b $VERSION https://chromium.googlesource.com/webm/libvpx "$WORK/src" 2> /dev/null
[ "$(git -C "$WORK/src" rev-parse HEAD)" = $COMMIT ] || { echo "$VERSION is not what it was" >&2; exit 1; }
docker run --rm -i --platform linux/386 -v "$WORK:/w:Z" -e OWNER="$(id -u):$(id -g)" "$IMAGE" bash -s <<'EOF'
source /root/bbndk/bbndk-env_10_3_1_995.sh > /dev/null
trap 'chown -R "$OWNER" /w' EXIT
set -e
build() { # folder, the target's name in libvpx, how the compiler's name begins, its flags
    mkdir "/w/$1"; cd "/w/$1"
    CC=$3-gcc-4.8.3 CXX=$3-g++-4.8.3 LD=$3-gcc-4.8.3 AR=$3-ar AS=$3-as STRIP=$3-strip NM=$3-nm ../src/configure --target="$2" \
        --disable-examples --disable-tools --disable-docs --disable-unit-tests --disable-vp9 --disable-vp8-encoder --disable-multithread \
        --disable-runtime-cpu-detect --disable-webm-io --disable-libyuv --enable-pic --extra-cflags="$4" > log 2>&1 || { tail log; exit 1; }
    make -j"$(nproc)" libvpx.a > log 2>&1 || { tail log; exit 1; }
}
build arm armv7-linux-gcc arm-unknown-nto-qnx8.0.0eabi "-march=armv7-a -mfpu=neon -mfloat-abi=softfp"
build x86 generic-gnu i486-pc-nto-qnx8.0.0 ""
EOF
OUT=thirdparty/vpx
mkdir -p $OUT/x86 $OUT/inc/vpx
cp "$WORK/arm/libvpx.a" $OUT/
cp "$WORK/x86/libvpx.a" $OUT/x86/
cp "$WORK"/src/vpx/{vp8,vp8dx,vpx_codec,vpx_decoder,vpx_frame_buffer,vpx_image,vpx_integer}.h $OUT/inc/vpx/
cp "$WORK"/src/{LICENSE,PATENTS} $OUT/
printf 'libvpx %s (%s), only its VP8 decoder.\nFrom https://chromium.googlesource.com/webm/libvpx, built by tools/build-vpx.sh.\n' $VERSION $COMMIT > $OUT/README.md
ls -l $OUT/libvpx.a $OUT/x86/libvpx.a
