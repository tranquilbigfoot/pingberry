#!/bin/bash
# Tests calls through a LiveKit server, as with Element Call, on Linux:
#   bash tools/test-room.sh
# A real server and LiveKit's own client for the others, all on a network without a way out.
# Needs Docker. What Matrix does, and the phone's sound, are not part of it.
set -euo pipefail
cd "$(dirname "$0")/.."
SFU=livekit/livekit-server:v1.14.1
docker image inspect $SFU > /dev/null 2>&1 || docker pull -q $SFU > /dev/null || SFU=livekit/livekit-server:latest
docker build -q -t pingberry-tests tests > /dev/null & A=$!
docker build -q -t pingberry-peer tests/room > /dev/null & B=$!
wait $A; wait $B
mkdir -p arm/tests; N=pingberry-room-$$; OUT=${KEEP:-$(mktemp -d)}; mkdir -p "$OUT"
trap 'docker rm -f $N-sfu $N-tls > /dev/null 2>&1; docker network rm $N > /dev/null 2>&1; [ -n "${KEEP:-}" ] || rm -rf "$OUT"' EXIT
docker run --rm --security-opt label=disable -v "$PWD:/src:ro" -v "$PWD/arm/tests:/out" -w /out -e OWNER="$(id -u):$(id -g)" pingberry-tests bash -c '
    trap "chown -R $OWNER /out" EXIT
    qmake-qt4 /src/tests/room/room.pro -o Makefile.room > /dev/null && make -s -f Makefile.room -j"$(nproc)" 2>&1 | grep -E "error|undefined|\*\*\*"; test "${PIPESTATUS[0]}" = 0'
docker network create --internal $N > /dev/null
docker run -d --name $N-sfu --network $N --network-alias sfu $SFU --dev --bind 0.0.0.0 > /dev/null
mkdir -p "$OUT/tls"
openssl req -x509 -newkey rsa:2048 -nodes -days 2 -subj /CN=tls -addext subjectAltName=DNS:tls -keyout "$OUT/tls/key.pem" -out "$OUT/tls/cert.pem" 2> /dev/null; chmod 644 "$OUT"/tls/*
docker run -d --name $N-tls --network $N --network-alias tls --security-opt label=disable -v "$OUT/tls:/tls:ro" pingberry-peer node tls.mjs > /dev/null
TOKEN=$(docker run --rm pingberry-peer node token.mjs pingberry)
peer() { docker run --rm --network $N pingberry-peer node peer.mjs "$@" > "$OUT/$1" 2>&1 || echo "$1 failed" >> "$OUT/$1"; }
# Our camera is on before theirs. The other way around is easier, as the first video decides
# which formats the server takes.
# Two from the start, two later so that there are more than the first places, one with a wrong key
peer peer1 440 0 19 k 80,200,100 12 7 & peer peer2 550 0 19 k 150,60,180 99 10 VP8 & peer peer3 660 6 12 k & peer peer4 770 7 11 k & peer peer5 330 1 17 x &
sleep 2
docker run --rm --network $N --security-opt label=disable -v "$PWD:/src:ro" -v "$PWD/arm/tests:/out:ro" -v "$OUT/tls:/tls:ro" pingberry-tests timeout 60 /out/room "$TOKEN" 15 > "$OUT/me" 2>&1 || echo "ended with an error" >> "$OUT/me"
wait
cat "$OUT/me"; grep -h 'heard pingberry\|noticed\|saw pingberry\|failed\|rror' "$OUT"/peer? | cut -c1-200 || true
bad=0
near() { # who heard whom, the tone, at least for how long
    awk -v w="$1" -v f="$2" -v t="$3" -v s="$4" '$1==w && $2=="heard" && $3==f && $4>t-12 && $4<t+12 && $7>=s {ok=1} END{exit !ok}' "$OUT"/{me,peer?} || { echo "MISSING: $1 hears $2 at $3 Hz for $4 s"; bad=1; }
}
near me peer1 440 12; near me peer2 550 12; near me peer3 660 6; near me peer4 770 5
near peer1 pingberry 880 13; near peer2 pingberry 880 13; near peer3 pingberry 880 6
grep -h 'me heard peer5\|peer5 heard pingberry' "$OUT"/{me,peer?} | grep -qv 'for 0.0 s' && { echo "WRONG: sound went through with a wrong key"; bad=1; }
saw() { # who saw whom, for at least how many pictures; ours are red
    awk -v w="$1" -v f="$2" -v n="$3" -v y="$4" -v u="$5" -v v="$6" 'function near(a,b){return a>b-14&&a<b+14} $1==w && $2=="saw" && $3==f {c=0; for(i=1;i<NF;i++){if($i=="y")a=$(i+1);if($i=="u")b=$(i+1);if($i=="v")d=$(i+1);if($(i+1)=="pictures")c=$i} if(near(a+0,y)&&near(b+0,u)&&near(d+0,v))t+=c} END{exit !(t>=n)}' "$OUT"/{me,peer?} || { echo "MISSING: $1 sees $2 for $3 pictures"; bad=1; }
}
saw me peer1 60 80 200 100; saw me peer2 60 150 60 180; grep -q '^me saw peer2 .* in VP8$' "$OUT/me" || { echo "MISSING: peer2's video in VP8"; bad=1; }
awk '/^video:/ {exit !($5 > 2 * $2)}' "$OUT/me" || { echo "MISSING: pictures of several packets"; bad=1; }
saw peer1 pingberry 100 93 100 193; saw peer2 pingberry 100 93 100 193; saw peer3 pingberry 40 93 100 193
for i in 1 2; do grep -q "^peer$i noticed that pingberry left -\?[01]\.[0-9] s after" "$OUT/peer$i" || { echo "MISSING: peer$i notices at once that we left"; bad=1; }; done
grep -h 'peer5 saw' "$OUT"/{me,peer?} && { echo "WRONG: video went through with a wrong key"; bad=1; }
[ $bad = 0 ] && echo "The call works" || { docker logs $N-sfu 2>&1 | grep -E '	WARN|	ERROR' | cut -c1-300 | tail -12; exit 1; }
