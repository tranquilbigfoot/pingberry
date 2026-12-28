#!/bin/bash
# Tests the core of the app on Linux, with a made-up server that also fails on purpose:
#   bash tools/test-linux.sh                  # everything
#   bash tools/test-linux.sh drafts           # only the tests with that name, see tests/tests.cpp
# Needs Docker. The first time, it makes the image and compiles everything. The screens, the
# Hub, calls and what BB10 does itself can only be tried on a phone.
set -euo pipefail
cd "$(dirname "$0")/.."
IMAGE=pingberry-tests
docker build -q -t $IMAGE tests > /dev/null
mkdir -p arm/tests
# No network but its own: the address is the one of Pin::testServer(). The sources can't be changed.
RUN=(docker run --rm --security-opt label=disable --network none --cap-add NET_ADMIN -v "$PWD:/src:ro" -v "$PWD/arm/tests:/out" -w /out)
"${RUN[@]}" -e OWNER="$(id -u):$(id -g)" $IMAGE bash -c '
    trap "chown -R $OWNER /out" EXIT
    qmake-qt4 /src/tests/tests.pro -o Makefile > /dev/null && make -s -j"$(nproc)" 2>&1 | grep -E "error|undefined|\*\*\*" ; test "${PIPESTATUS[0]}" = 0'
NAMES=("$@")
[ $# -gt 0 ] || mapfile -t NAMES < <("${RUN[@]}" $IMAGE ./tests -functions 2>/dev/null | sed 's/()$//')
# Each test has a container with a server of its own, several at a time
one() {
    if out=$("${RUN[@]}" $IMAGE bash -c '
        ip link set lo up; ip addr add 192.168.80.1/32 dev lo
        node /src/tests/server.js > /tmp/server.txt 2>&1 & until grep -q ready /tmp/server.txt 2>/dev/null; do sleep 0.05; done
        timeout 100 ./tests -silent '"$1"' 2>&1; code=$?; grep -A5 Error /tmp/server.txt; exit $code' 2>&1); then echo "ok      $1"
    else echo "FAILED  $1"; echo "$out" | grep -v '^QDEBUG\|^QWARN\|^\[' | sed 's/^/        /' | tail -25; return 1; fi
}
export -f one; export IMAGE; export RUNS="$(declare -p RUN)"
printf '%s\n' "${NAMES[@]}" | xargs -P 6 -I{} bash -c 'eval "$RUNS"; one {}' && echo "All ${#NAMES[@]} tests passed" || { echo "Some tests failed"; exit 1; }
