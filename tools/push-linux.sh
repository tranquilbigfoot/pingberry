#!/bin/bash
# Installs the package on a phone from Linux and opens it, with the SDK in a Docker image.
# The app's data stays, as with any newer build. Development mode has to be on in the phone:
# Settings, Security and Privacy, Development Mode.
#   bash tools/push-linux.sh                 # over USB
#   bash tools/push-linux.sh 192.168.1.20    # over Wi-Fi, with the address of the phone
# It asks for the password of the phone, and tries it only once: too many wrong ones erase
# a BlackBerry. To not be asked, put it in ~/.config/pingberry/phone-password, which only you may
# be able to read (chmod 600), or in the file that BB_PASSWORD_FILE names. If the phone refuses it, the
# file isn't used again until it is changed. BB_PASSWORD can hold the password too.
# Pingberry, HomeBerry and Tootberry share the file, so a wrong password is only tried once in all.
# The phone can install the app without ever saying so. BB_WAIT is how many seconds to wait, 300 if not set.
set -euo pipefail
cd "$(dirname "$0")/.."

IMAGE=${BB10_NDK_IMAGE:-yamsergey/bb10-ndk:0.6}
PHONE=${1:-169.254.0.1}
BAR=arm/o.le-v7/Pingberry.bar
WAIT=${BB_WAIT:-300}
PASSWORD_FILE=${BB_PASSWORD_FILE:-$HOME/.config/pingberry/phone-password}
REFUSED=$PASSWORD_FILE.refused

if [ ! -f "$BAR" ]; then
    echo "There is no $BAR yet. Build it first: bash tools/build-linux.sh" >&2
    exit 1
fi
# Before asking for the password
if ! PHONE="$PHONE" timeout 5 bash -c 'exec 3<> "/dev/tcp/$PHONE/443"' 2> /dev/null; then
    echo "No answer from $PHONE. Is the phone connected, and Development Mode on?" >&2
    exit 1
fi

VERSION=$(unzip -p "$BAR" META-INF/MANIFEST.MF | tr -d '\r' | sed -n 's/^Package-Version: //p')
echo "Pingberry $VERSION, built $(date -r "$BAR" '+%d %b %H:%M'), to $PHONE"
FROM_FILE=
if [ -z "${BB_PASSWORD+set}" ] && [ -e "$PASSWORD_FILE" ]; then
    if [ -n "$(find -L "$PASSWORD_FILE" -perm /077)" ]; then
        echo "Others can read $PASSWORD_FILE. Run this first: chmod 600 $PASSWORD_FILE" >&2
        exit 1
    fi
    if [ -e "$REFUSED" ] && [ ! "$PASSWORD_FILE" -nt "$REFUSED" ]; then
        echo "The phone refused the password in $PASSWORD_FILE last time. Correct it there first." >&2
        exit 1
    fi
    IFS= read -r BB_PASSWORD < "$PASSWORD_FILE" || true # there may be no line end
    if [ -z "$BB_PASSWORD" ]; then
        echo "There is no password in $PASSWORD_FILE." >&2
        exit 1
    fi
    FROM_FILE=1
    echo "Using the password in $PASSWORD_FILE"
elif [ -n "${BB_PASSWORD_FILE:-}" ] && [ -z "${BB_PASSWORD+set}" ]; then
    echo "There is no $PASSWORD_FILE" >&2
    exit 1
fi
if [ -z "${BB_PASSWORD+set}" ]; then
    if [ ! -t 0 ]; then
        echo "Run this in a terminal, as it asks for the phone's password." >&2
        exit 1
    fi
    read -rsp "Password of the phone (empty if it has none): " BB_PASSWORD
    echo
fi
export BB_PASSWORD

echo "After \"Processing\", the phone can be quiet for minutes. Keep it unlocked."
# The package goes in through stdin, so nothing of the project is shared with the container
OUT=$(mktemp)
trap 'rm -f "$OUT"' EXIT
CODE=0
# -Xint: the 32-bit JVM's compiler crashes under emulation on Apple silicon (harmless on real x86)
docker run --rm -i --network host --platform linux/386 -e BB_PASSWORD -e PHONE="$PHONE" -e WAIT="$WAIT" -e JAVA_TOOL_OPTIONS=-Xint "$IMAGE" bash -c '
    source /root/bbndk/bbndk-env_10_3_1_995.sh > /dev/null
    cat > /tmp/Pingberry.bar
    login=(-device "$PHONE")
    if [ -n "$BB_PASSWORD" ]; then login+=(-password "$BB_PASSWORD"); fi
    exec timeout "$WAIT" blackberry-deploy -installApp -launchApp "${login[@]}" -package /tmp/Pingberry.bar
' < "$BAR" 2>&1 | tee "$OUT" || CODE=$?

# Not a second time by itself, whatever the words of the refusal are
if [ -n "$FROM_FILE" ]; then
    if grep -qiE 'password|authenticat|attempt|credential' "$OUT" && ! grep -q 'result::success' "$OUT"; then
        touch "$REFUSED"
        echo "The phone may have refused the password, so $PASSWORD_FILE isn't used again until you change it." >&2
        echo "If it is right after all, run: touch $PASSWORD_FILE" >&2
    else
        rm -f "$REFUSED"
    fi
fi
if [ "$CODE" -eq 124 ]; then
    echo "The phone did not answer within $WAIT seconds, but it may have installed the app." >&2
    echo "Look before trying again: in Pingberry, Settings, Help and about, Debug log, save the log." >&2
    echo "Its first line should say $VERSION." >&2
    exit 2
fi
if [ "$CODE" -ne 0 ] || ! grep -q 'result::success' "$OUT"; then
    echo "Pingberry was not installed, or did not open. See above." >&2
    exit 1
fi
echo "Pingberry $VERSION is on the phone."
