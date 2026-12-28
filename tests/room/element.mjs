// Someone with Element's library (matrix-js-sdk) and LiveKit's client: element.mjs <name> <room> <room of crash>
// alice waits to be called, answers, leaves, then calls herself. bob joins that call later and leaves early.
import * as sdk from "matrix-js-sdk";
import { logger } from "matrix-js-sdk/lib/logger.js";
import { createHash } from "node:crypto";
import { createRequire } from "node:module";
const load = createRequire("/peer/"), { AudioFrame, AudioSource, AudioStream, EncryptionType, LocalAudioTrack, Room, RoomEvent, TrackKind, TrackPublishOptions, TrackSource } = load("@livekit/rtc-node");
const { FfiClient } = load("/peer/node_modules/@livekit/rtc-node/dist/ffi_client.cjs");
const { E2eeRequest, FrameCryptorSetKeyIndexRequest, KeyDerivationFunction, SetKeyRequest } = load("@livekit/rtc-ffi-bindings");
const [name, roomId, crashRoom] = process.argv.slice(2), HS = "http://192.168.80.1:8009", RATE = 48000, tone = name === "alice" ? 440 : 550;
const sleep = ms => new Promise(done => setTimeout(done, ms)), begun = Date.now();
const say = text => console.log(`${name} ${((Date.now() - begun) / 1000).toFixed(1)}: ${text}`);
logger.setLevel?.("error"); for (const k of ["debug", "info", "warn", "trace"]) console[k] = () => {};
const until = async (what, test, ms = 25000) => { for (const t = Date.now(); !test();) { if (Date.now() - t > ms) { say("MISSING: " + what); process.exit(1); } await sleep(100); } };
const login = await sdk.createClient({ baseUrl: HS }).loginRequest({ type: "m.login.password", identifier: { type: "m.id.user", user: name }, password: "password" });
const client = sdk.createClient({ baseUrl: HS, userId: login.user_id, deviceId: login.device_id, accessToken: login.access_token });
await client.initRustCrypto({ useIndexedDB: false });
await client.startClient({ initialSyncLimit: 5 });
await until("first sync", () => client.isInitialSyncComplete());
const room = client.getRoom(roomId), session = client.matrixRTC.getRoomSession(room);
const members = (s = session) => s.memberships.map(m => m.userId + ":" + m.deviceId);
const phone = () => members().filter(m => m.startsWith("@pingberry")).length;
let ring = 0; const answered = new Set();
client.on("Room.timeline", async (event, r, start, removed, data) => {
    if (!data?.liveEvent || r?.roomId !== roomId) return;
    await client.decryptEventIfNeeded(event);
    if (event.getType() === "org.matrix.msc4075.rtc.notification" && event.getSender() === "@pingberry:hs") {
        const c = event.getContent(), about = event.getRelation();
        say(`rung: ${c.notification_type}, ${c["m.call.intent"]}, encrypted ${event.isEncrypted()}, for me ${c["m.mentions"]?.user_ids?.includes(login.user_id)}, about our membership ${about?.event_id === session.memberships[0]?.eventId}`); ring++;
    }
});
const ffi = (roomHandle, message) => FfiClient.instance.request({ message: { case: "e2ee", value: new E2eeRequest({ roomHandle, message }) } });
async function call(seconds, joinConfig, label) {
    const proof = await client.getOpenIdToken(), service = HS.replace("8009", "8080");
    const old = `${login.user_id}:${login.device_id}`;
    let me = old, answer;
    if (name === "bob") { // as newer apps do it, where the server for the sound has another name for him
        answer = await fetch("http://jwt:8080/get_token", { method: "POST", body: JSON.stringify({ room_id: roomId, slot_id: "m.call#ROOM", openid_token: proof,
            member: { id: old, claimed_user_id: login.user_id, claimed_device_id: login.device_id } }) });
        const parts = [login.user_id, login.device_id, old], text = process.env.OLD ? parts.join("|") : JSON.stringify(parts);
        if (answer.ok) me = createHash("sha256").update(text).digest("base64").replace(/=+$/, "");
        say(`login under another name: ${answer.status}`);
    }
    if (!answer?.ok) answer = await fetch(service.replace("192.168.80.1", "jwt") + "/sfu/get", { method: "POST", body: JSON.stringify({ room: roomId, openid_token: proof, device_id: login.device_id }) });
    const { url, jwt } = await answer.json();
    say(`named ${JSON.parse(Buffer.from(jwt.split(".")[1], "base64url")).sub === me ? "as expected" : "otherwise"}`);
    const media = new Room(), heard = {}, held = []; let handle, sid;
    const setKey = (key, keyIndex, identity) => {
        if (identity === old) identity = me;
        ffi(handle, { case: "setKey", value: new SetKeyRequest({ participantIdentity: identity, key, keyIndex }) });
        if (identity === me) ffi(handle, { case: "cryptorSetKeyIndex", value: new FrameCryptorSetKeyIndexRequest({ participantIdentity: me, trackSid: sid, keyIndex }) });
    };
    const onKey = (key, index, parts, identity) => { say(`key ${index} of ${identity === old ? "me" : identity.split(":")[0]}`); sid ? setKey(key, index, identity) : held.push([key, index, identity]); };
    session.on("encryption_key_changed", onKey);
    media.on(RoomEvent.TrackSubscribed, async (track, publication, person) => {
        if (track.kind !== TrackKind.KIND_AUDIO) return;
        const all = heard[person.identity] ??= [];
        for await (const { data: d } of new AudioStream(track, RATE, 1)) {
            let ups = 0, loud = 0;
            for (let i = 1; i < d.length; i++) { if (d[i - 1] < 0 && d[i] >= 0) ups++; loud = Math.max(loud, Math.abs(d[i])); }
            if (loud > 2000) all.push({ ups, size: d.length });
        }
    });
    session.join({ userId: login.user_id, deviceId: login.device_id, memberId: old }, [{ type: "livekit", livekit_service_url: "http://jwt:8080", livekit_alias: roomId }],
        { manageMediaKeys: true, unstableSendStickyEvents: false, useKeyDelay: 2000, ...joinConfig });
    await media.connect(url, jwt, { autoSubscribe: true, dynacast: false, encryption: { encryptionType: EncryptionType.GCM, keyProviderOptions: { ratchetSalt: new TextEncoder().encode("LKFrameEncryptionKey"),
        ratchetWindowSize: 0, failureTolerance: -1, keyRingSize: 256, keyDerivationFunction: KeyDerivationFunction.HKDF } } });
    handle = media.e2eeManager.roomHandle;
    const source = new AudioSource(RATE, 1), options = new TrackPublishOptions(); options.source = TrackSource.SOURCE_MICROPHONE;
    sid = (await media.localParticipant.publishTrack(LocalAudioTrack.createAudioTrack("tone", source), options)).sid;
    held.forEach(k => setKey(...k));
    let speaking = true;
    const speak = (async () => { for (let n = 0; speaking; n += 480) {
        const data = new Int16Array(480); for (let i = 0; i < 480; i++) data[i] = Math.sin(2 * Math.PI * tone * (n + i) / RATE) * 12000;
        await source.captureFrame(new AudioFrame(data, RATE, 1, 480)); } })();
    if (typeof seconds === "number") await sleep(seconds * 1000); else await seconds();
    speaking = false; await speak; session.off("encryption_key_changed", onKey);
    for (const [who, all] of Object.entries(heard)) { const s = all.reduce((t, f) => t + f.size, 0) / RATE; if (s) say(`${label} heard ${who.split(":")[0]} ${Math.round(all.reduce((t, f) => t + f.ups, 0) / s)} Hz for ${s.toFixed(1)} s`); }
    await media.disconnect(); await (session.leave ?? session.leaveRoomSession).call(session, 5000); say(`${label} over`);
}
say("ready");
if (name === "alice") {
    const crashed = (async () => { const s = client.matrixRTC.getRoomSession(client.getRoom(crashRoom)); // whoever disappears is taken out
        await until("crash in the call", () => members(s).length === 1, 40000); const at = Date.now();
        await until("crash taken out", () => members(s).length === 0, 40000); say(`crash was taken out after ${Math.round((Date.now() - at) / 1000)} s`); })();
    await until("the phone in the call", phone); await until("ringing", () => ring);
    await call(7, {}, "first call");
    await until("the phone leaves the first call", () => !phone());
    await sleep(1000);
    await call(async () => { await until("the phone answers", phone); await until("the phone leaves", () => !phone(), 40000); }, { notificationType: "ring" }, "second call");
    await crashed;
} else {
    await until("the second call", () => phone() && members().length === 2 && ring && session.memberships[0].userId === "@alice:hs", 45000);
    await sleep(2000); await call(8, {}, "second call");
}
say("done"); await client.logout(true).catch(() => {}); process.exit(0);
