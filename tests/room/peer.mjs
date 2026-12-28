// Someone else in the call: node peer.mjs <name> <tone in Hz> <seconds to wait> <seconds to stay> <key>
// [<color as y,u,v> <seconds until the camera goes off> <until it goes on> <H264 or VP8>]
// Sends a tone and perhaps video of one color, locked with the key, and prints which tones it hears from whom.
import { AudioFrame, AudioSource, AudioStream, EncryptionType, LocalAudioTrack, Room, RoomEvent, TrackKind, TrackPublishOptions, TrackSource, LocalVideoTrack, VideoBufferType, VideoCodec, VideoFrame, VideoSource, VideoStream, dispose } from "@livekit/rtc-node";
import { createRequire } from "node:module";
import { KeyDerivationFunction, LocalTrackMuteRequest } from "@livekit/rtc-ffi-bindings";
import { AccessToken } from "livekit-server-sdk";
const { FfiClient } = createRequire("/peer/")("/peer/node_modules/@livekit/rtc-node/dist/ffi_client.cjs");
const [name, tone, wait, stay, key, color, dark, light = 0, codec = "H264"] = process.argv.slice(2), RATE = 48000;
const sleep = ms => new Promise(done => setTimeout(done, ms));
await sleep(wait * 1000);
const token = new AccessToken("devkey", "secret", { identity: name });
token.addGrant({ room: "test", roomJoin: true, canPublish: true, canSubscribe: true });
const raw = n => new Uint8Array(16).fill(key.charCodeAt(0) + n), room = new Room(), heard = {};
const seen = [];
room.on(RoomEvent.TrackSubscribed, async (track, publication, person) => {
    if (track.kind === TrackKind.KIND_VIDEO) {
        if (person.identity !== "pingberry") return;
        for await (const { frame } of new VideoStream(track)) {
            const f = frame.convert(VideoBufferType.I420), n = f.width * f.height, mid = n / 2 + f.width / 2 | 0, c = n + (f.height / 4 | 0) * (f.width / 2) + f.width / 4 | 0;
            seen.push({ at: Date.now(), what: `${f.width}x${f.height}`, y: f.data[mid], u: f.data[c], v: f.data[c + n / 4] });
        }
        return;
    }
    if (track.kind !== TrackKind.KIND_AUDIO) return;
    const begun = Date.now();
    for await (const frame of new AudioStream(track, RATE, 1)) {
        // By halves, as the key changes in the middle
        const all = heard[person.identity] ??= []; const d = frame.data;
        let ups = 0, loud = 0;
        for (let i = 1; i < d.length; i++) { if (d[i - 1] < 0 && d[i] >= 0) ups++; loud = Math.max(loud, Math.abs(d[i])); }
        if (loud > 2000) all.push({ at: Date.now(), ups, size: d.length });
    }
});
await room.connect("ws://sfu:7880", await token.toJwt(), { autoSubscribe: true, dynacast: false, encryption: { encryptionType: EncryptionType.GCM,
    keyProviderOptions: { sharedKey: raw(0), ratchetSalt: new TextEncoder().encode("LKFrameEncryptionKey"), ratchetWindowSize: 0, failureTolerance: -1, keyRingSize: 16, keyDerivationFunction: KeyDerivationFunction.HKDF } } });
room.e2eeManager.keyProvider?.setSharedKey(raw(1), 1);
const source = new AudioSource(RATE, 1), options = new TrackPublishOptions();
options.source = TrackSource.SOURCE_MICROPHONE;
await room.localParticipant.publishTrack(LocalAudioTrack.createAudioTrack("tone", source), options);
const end = Date.now() + stay * 1000;
let gone = 0;
room.on(RoomEvent.ParticipantDisconnected, person => { if (person.identity === "pingberry") gone = Date.now(); });
if (color) (async () => {
    const off = Date.now() + dark * 1000; await sleep(light * 1000);
    const [y, u, v] = color.split(",").map(Number), W = 640, H = 360, camera = new VideoSource(W, H), how = new TrackPublishOptions();
    how.source = TrackSource.SOURCE_CAMERA; how.videoCodec = VideoCodec[codec]; how.simulcast = true;
    const track = LocalVideoTrack.createVideoTrack("camera", camera);
    await room.localParticipant.publishTrack(track, how);
    for (let i = 0; Date.now() < Math.min(end, off); i++) {
        const data = new Uint8Array(W * H * 1.5).fill(y, 0, W * H).fill(u, W * H, W * H * 1.25).fill(v, W * H * 1.25);
        for (let x = 0; x < 40; x++) data[(i * 4 % 300) * W + x] = 235; // something that moves
        if (codec === "VP8") for (let x = 0; x < W * 60; x++) data[x] = 100 + Math.random() * 40; // and too much for one packet
        camera.captureFrame(new VideoFrame(data, W, H, VideoBufferType.I420)); await sleep(50);
    }
    if (off < end) FfiClient.instance.request({ message: { case: "localTrackMute", value: new LocalTrackMuteRequest({ trackHandle: track.ffi_handle.handle, mute: true }) } });
})().catch(e => console.log(`${name} failed: ${e}`));
for (let n = 0; Date.now() < end; n += 480) {
    const data = new Int16Array(480);
    for (let i = 0; i < 480; i++) data[i] = Math.sin(2 * Math.PI * tone * (n + i) / RATE) * 12000;
    await source.captureFrame(new AudioFrame(data, RATE, 1, 480));
}
for (const [who, all] of Object.entries(heard)) {
    const seconds = all.reduce((s, f) => s + f.size, 0) / RATE, ups = all.reduce((s, f) => s + f.ups, 0);
    console.log(`${name} heard ${who} ${Math.round(ups / seconds)} Hz for ${seconds.toFixed(1)} s, the last ${((end - (all.at(-1)?.at ?? 0)) / 1000).toFixed(1)} s before the end`);
}
if (seen.length) console.log(`${name} noticed that pingberry left ${gone ? ((gone - seen.at(-1).at) / 1000).toFixed(1) + " s after the last picture" : "never"}`);
if (seen.length) { const m = seen[seen.length >> 1]; let gap = 0; seen.forEach((f, i) => { if (i) gap = Math.max(gap, f.at - seen[i - 1].at); });
    console.log(`${name} saw pingberry ${seen.length} pictures of ${m.what}, y ${m.y} u ${m.u} v ${m.v}, longest break ${(gap / 1000).toFixed(1)} s, the last ${((end - seen.at(-1).at) / 1000).toFixed(1)} s before the end`); }
await room.disconnect(); await dispose(); process.exit(0);
