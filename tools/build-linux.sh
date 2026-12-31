#!/bin/bash
# Builds Pingberry for the phone on Linux, with the BlackBerry SDK in a Docker image.
# Run it from anywhere:
#   bash tools/build-linux.sh          # with the buildId in bar-descriptor.xml
#   bash tools/build-linux.sh 220      # with another one, without changing the file
# The package is arm/o.le-v7/Pingberry.bar. Needs Docker, and Node.js for checking the QML.
set -euo pipefail
cd "$(dirname "$0")/.."

IMAGE=${BB10_NDK_IMAGE:-yamsergey/bb10-ndk:0.6}
BUILD_ID=${1:-$(sed -n 's:.*<buildId>\([0-9]*\)</buildId>.*:\1:p' bar-descriptor.xml)}
if ! [[ $BUILD_ID =~ ^[0-9]+$ ]]; then
    echo "The buildId has to be a number: '$BUILD_ID'" >&2
    exit 1
fi

# The QML, which the compiler doesn't read. The SDK's descriptions are copied out of the image once.
TYPES=arm/sdk/armle-v7/usr/lib/qt4/imports
if [ ! -d "$TYPES/bb" ]; then
    rm -rf arm/sdk.part
    mkdir -p "arm/sdk.part/armle-v7/usr/lib/qt4/imports"
    docker run --rm --platform linux/386 "$IMAGE" \
        tar -C /root/bbndk/target_10_3_1_995/qnx6/armle-v7/usr/lib/qt4/imports -cf - bb |
        tar -C "arm/sdk.part/armle-v7/usr/lib/qt4/imports" -xf -
    rm -rf arm/sdk
    mv arm/sdk.part arm/sdk
fi
QNX_TARGET=$PWD/arm/sdk node tools/check-qml.js

# Packaging on Linux sorts this file in another way than on Windows, so it is put back
INDEX=assets/.assets.index
SAVED=$(mktemp)
cp "$INDEX" "$SAVED"
trap 'cat "$SAVED" > "$INDEX"; rm -f "$SAVED"' EXIT

# -Xint: the 32-bit JVM of the packager crashes under emulation on Apple silicon (harmless on real x86)
# Z lets the container in where SELinux is on, as on Fedora. The image works as root,
# so what it made is handed back to the user at the end.
docker run --rm -i --platform linux/386 -v "$PWD:/src:Z" -w /src \
    -e BUILD_ID="$BUILD_ID" -e OWNER="$(id -u):$(id -g)" \
    -e JAVA_TOOL_OPTIONS=-Xint "$IMAGE" bash -s <<'EOF'
source /root/bbndk/bbndk-env_10_3_1_995.sh > /dev/null
trap 'chown -R "$OWNER" arm assets/translations assets/.assets.index' EXIT
set -e
make -C translations release
mkdir -p arm/o.le-v7/.obj
(cd arm
 qmake -spec $QNX_TARGET/usr/share/qt4/mkspecs/blackberry-armv7le-qcc \
     CONFIG+=debug_and_release CONFIG+=device -o Makefile ../MatrixClient.pro
 make -j"$(nproc)" release)
# What starts the app, see there
qcc -Vgcc_ntoarmv7le -Os -Wall -fPIE -pie -o arm/o.le-v7/Pingberry start/start.c
# The background program
mkdir -p arm/service
(cd arm/service
 qmake -spec $QNX_TARGET/usr/share/qt4/mkspecs/blackberry-armv7le-qcc -o Makefile ../../service/PingberryService.pro
 make -j"$(nproc)")
blackberry-nativepackager -package arm/o.le-v7/Pingberry.bar -buildId "$BUILD_ID" \
    bar-descriptor.xml -configuration Device-Release -devMode
EOF
echo "Build $BUILD_ID: $PWD/arm/o.le-v7/Pingberry.bar"
