#!/bin/bash
# Tests calls as Element Call makes them, on Linux, with everything real but the phone:
#   bash tools/test-element.sh         with the older service that lets people into calls
#   bash tools/test-element.sh new     with the current one, which asks Synapse who is in the chat
# A Matrix server (Synapse), the service that lets people into LiveKit, LiveKit itself, and as
# the others Element's own library. All on a network without a way out. Needs Docker.
set -euo pipefail
cd "$(dirname "$0")/.."
SFU=livekit/livekit-server:v1.14.1 HS=ghcr.io/element-hq/synapse:latest JWT=ghcr.io/element-hq/lk-jwt-service:0.4.1
NEW=${1:-}; [ "$NEW" = new ] && JWT=ghcr.io/element-hq/lk-jwt-service:latest
docker build -q -t pingberry-tests tests > /dev/null & A=$!
docker build -q -t pingberry-peer tests/room > /dev/null & B=$!
wait $A; wait $B
mkdir -p arm/tests; N=pingberry-element-$$; OUT=${KEEP:-$(mktemp -d)}; mkdir -p "$OUT"
trap 'docker rm -f -v $N-sfu $N-hs $N-jwt > /dev/null 2>&1; docker network rm $N > /dev/null 2>&1; [ -n "${KEEP:-}" ] || rm -rf "$OUT"' EXIT
docker network create --internal --subnet 192.168.80.0/24 --ip-range 192.168.80.128/25 --gateway 192.168.80.254 $N > /dev/null
docker run -d --name $N-sfu --network $N --network-alias sfu $SFU --dev --bind 0.0.0.0 > /dev/null
AS='{id: jwt, as_token: for-the-test-a, hs_token: for-the-test-b, sender_localpart: _jwt, url: null, rate_limited: false,
  namespaces: {users: [{exclusive: false, regex: ".*"}]}, io.element.msc4502.scopes: ["urn:matrix:client:io.element.msc4502:rooms:is_joined"],
  io.element.msc4512.proxy_prefix: "rtc/livekit", io.element.msc4512.proxy_url: "http://jwt:8080"}'
EXTRA=""; MORE=()
if [ "$NEW" = new ]; then
    echo "$AS" > "$OUT/as.yaml"; chmod 644 "$OUT/as.yaml"; chmod 755 "$OUT"
    EXTRA=", msc4502_enabled: true, msc4512_enabled: true"
    MORE=(--security-opt label=disable -v "$OUT/as.yaml:/as.yaml:ro")
fi
docker run -d --name $N-jwt --network $N --network-alias jwt "${MORE[@]}" -e LIVEKIT_HS_SERVER_NAME=hs -e LIVEKIT_AS_REGISTRATION_FILE=${NEW:+/as.yaml} \
    -e LIVEKIT_CS_API_URL_OVERRIDES=hs=http://hs:8009 -e LIVEKIT_URL=ws://sfu:7880 -e LIVEKIT_KEY=devkey -e LIVEKIT_SECRET=secret \
    -e LIVEKIT_JWT_BIND=:8080 -e LIVEKIT_FULL_ACCESS_HOMESERVERS=hs -e LIVEKIT_INSECURE_SKIP_VERIFY_TLS=YES_I_KNOW_WHAT_I_AM_DOING $JWT > /dev/null
docker run -d --name $N-hs --network $N --ip 192.168.80.1 --network-alias hs "${MORE[@]}" -e EXTRA="$EXTRA" --entrypoint sh $HS -c '
    mkdir -p /data; cd /data; openssl req -x509 -newkey rsa:2048 -nodes -keyout key.pem -out cert.pem -subj /CN=hs -days 30 2> /dev/null
    cat > hs.yaml <<Y
server_name: hs
public_baseurl: http://192.168.80.1:8009/
pid_file: /data/pid
listeners:
  - {port: 8009, bind_addresses: ["0.0.0.0"], type: http, resources: [{names: [client], compress: false}]}
  - {port: 8448, bind_addresses: ["0.0.0.0"], type: http, tls: true, resources: [{names: [federation, openid], compress: false}]}
tls_certificate_path: /data/cert.pem
tls_private_key_path: /data/key.pem
database: {name: sqlite3, args: {database: /data/hs.db}}
media_store_path: /data/media
signing_key_path: /data/signing.key
enable_registration: true
enable_registration_without_verification: true
report_stats: false
trusted_key_servers: []
max_event_delay_duration: 24h
experimental_features: {msc4143_enabled: true, msc4354_enabled: true$EXTRA}
$([ -z "$EXTRA" ] || echo "app_service_config_files: [/as.yaml]")
extra_well_known_client_content: {org.matrix.msc4143.rtc_foci: [{type: livekit, livekit_service_url: "http://jwt:8080"}]}
rc_message: {per_second: 1000, burst_count: 1000}
rc_registration: {per_second: 1000, burst_count: 1000}
rc_login: {address: {per_second: 1000, burst_count: 1000}, account: {per_second: 1000, burst_count: 1000}}
rc_joins: {local: {per_second: 1000, burst_count: 1000}}
Y
    python -m synapse.app.homeserver -c hs.yaml --generate-keys && exec python -m synapse.app.homeserver -c hs.yaml' > /dev/null
docker run --rm --security-opt label=disable -v "$PWD:/src:ro" -v "$PWD/arm/tests:/out" -w /out -e OWNER="$(id -u):$(id -g)" pingberry-tests bash -c '
    trap "chown -R $OWNER /out" EXIT
    qmake-qt4 /src/tests/room/element.pro -o Makefile.element > /dev/null && make -s -f Makefile.element -j"$(nproc)" 2>&1 | grep -E "error|undefined|\*\*\*"; test "${PIPESTATUS[0]}" = 0'
for i in $(seq 60); do docker exec $N-hs python -c 'import urllib.request as u; u.urlopen("http://localhost:8009/health")' 2> /dev/null && break; sleep 0.5; done
ROOMS=($(docker run --rm --network $N pingberry-peer node setup.mjs)) || { docker logs $N-hs 2>&1 | tail -20; exit 1; }
phone() { docker run --rm --network $N --security-opt label=disable -v "$PWD/arm/tests:/out:ro" pingberry-tests timeout 80 /out/element "$1" "$2" > "$OUT/$1" 2> "$OUT/$1.log" || echo "$1 ended with an error" >> "$OUT/$1"; }
peer() { docker run --rm --network $N -e OLD="$([ "$NEW" = new ] || echo 1)" pingberry-peer timeout 90 node element.mjs "$1" "${ROOMS[@]}" > "$OUT/$1" 2>&1 || echo "$1 ended with an error" >> "$OUT/$1"; }
peer alice & peer bob &
for i in $(seq 100); do grep -qs ready "$OUT/alice" && grep -qs ready "$OUT/bob" && break; sleep 0.2; done
grep -qs ready "$OUT/alice" && grep -qs ready "$OUT/bob" || { echo 'The others did not start'; cat "$OUT"/{alice,bob}; docker logs $N-jwt 2>&1 | tail -5; exit 1; }
phone pingberry "${ROOMS[0]}" & phone crash "${ROOMS[1]}" &
# No use in waiting for the rest once someone failed
while [ -n "$(jobs -r)" ]; do
    if grep -qs 'MISSING\|FAILED\|with an error' "$OUT"/{pingberry,alice,bob}; then sleep 1; docker ps -q --filter network=$N --filter ancestor=pingberry-peer --filter ancestor=pingberry-tests | xargs -r docker kill > /dev/null; break; fi
    sleep 0.5
done
wait
cat "$OUT"/{pingberry,crash,alice,bob} | grep -v '"level"\|a way\|addresses' | cut -c1-220
bad=0
near() { # who, in which call, heard whom, the tone, at least for how long
    awk -v c="$2" -v f="$3" -v t="$4" -v s="$5" '$3==c && $4=="call" && $5=="heard" && $6==f && $7>t-40 && $7<t+40 && $10>=s {ok=1} END{exit !ok}' "$OUT/$1" || { echo "MISSING: $1 hears $3 at $4 Hz for $5 s in the $2 call"; bad=1; }
}
near pingberry first @alice 440 4; near alice first @pingberry 880 4
near pingberry second @alice 440 18; grep -q "bob .*login under another name: 200" "$OUT/bob" && BOB=hashed || BOB=@bob
near pingberry second $BOB 550 5; near alice second @pingberry 880 18; near bob second @pingberry 880 5
grep -q 'rung: ring, video, encrypted true, for me true, about our membership true' "$OUT/alice" || { echo "MISSING: the ringing"; bad=1; }
grep -q 'crash was taken out' "$OUT/alice" || { echo "MISSING: taking out who disappeared"; bad=1; }
grep -h 'MISSING\|FAILED\|with an error' "$OUT"/{pingberry,crash,alice,bob} && bad=1
[ $bad = 0 ] || docker logs $N-jwt 2>&1 | tail -8 | cut -c1-250
[ $bad = 0 ] && echo "Calls as in Element Call work" || exit 1
