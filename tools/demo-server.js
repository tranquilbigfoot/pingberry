// A made-up Matrix server for the app in the simulator, for tests and screenshots:
//   node tools/demo-server.js        listens on port 8009
// Nobody and nothing in it is real. It knows only what the app asks for, and checks the keys
// and signatures of a sign-up as other apps would. The invite code is BERRY-DEMO.
const http = require("http"), crypto = require("crypto"), fs = require("fs"), path = require("path");
const SERVER = "pingberry.online", now = Date.now(), MIN = 60000, HOUR = 60 * MIN, DAY = 24 * HOUR;
const id = pin => "@" + pin + ":" + SERVER;
const P = { sam: ["2c4e19f0", "Sam"], maya: ["2bf1c34a", "Maya Okafor"], jonas: ["2a9d07e1", "Jonas Lind"], priya: ["5c3e81b6", "Priya Raman"], theo: ["2d77f0a9", "Theo Marchi"], lena: ["33c08e5d", "Lena Vogt"] };
const status = { maya: ["🎧", "New headphones, who dis"], jonas: ["🏔️", "Out on the trail"], priya: ["📚", "Reading"], lena: ["☕", "Coffee first"] };
const users = { "2c4e19f0": "demo password" }, tokens = {}, account = {}, sessions = {}, invites = {}, keys = {}, devices = {}, backups = {}, log = [];
let count = 0;

const say = (who, ago, body, more) => ({ who, ago, content: { msgtype: "m.text", body, ...more } });
const rooms = [
    { id: "!maya", with: ["maya"], unread: 2, events: [say("sam", 3 * HOUR, "Did the Classic arrive?"), say("maya", 3 * HOUR - 4 * MIN, "Yes!! And it still has the best keyboard ever made"),
        say("sam", 3 * HOUR - 6 * MIN, "Told you 😄"), say("maya", 52 * MIN, "Look what I found on the way home", { msgtype: "m.image", filename: "sunset.png", url: "mxc://" + SERVER + "/photo", info: { w: 1200, h: 800, mimetype: "image/png", size: 100000 } }),
        say("sam", 40 * MIN, "Wow. Is that from the ridge?"), say("maya", 12 * MIN, "Yep, twenty minutes from town. We should go on Saturday"), say("maya", 11 * MIN, "I'll bring the good coffee ☕")], reactions: [[3, "sam", "😍"]] },
    { id: "!club", name: "Keyboard Club", picture: "club", with: ["maya", "jonas", "priya", "theo", "lena"], unread: 5, events: [say("theo", 5 * HOUR, "Trackpad or touch screen? Wrong answers only"), say("priya", 5 * HOUR - 3 * MIN, "Voice dictation 🙃"),
        say("jonas", 5 * HOUR - 7 * MIN, "I type with my eyes closed, so neither"), say("sam", 4 * HOUR, "Trackpad. Fight me."), say("lena", 35 * MIN, "Found a Passport in a drawer. It booted!"), say("theo", 30 * MIN, "Passport people are the best people"),
        say("jonas", 26 * MIN, "Can we meet up and compare shortcuts?"), say("priya", 22 * MIN, "Friday at the usual place?")], reactions: [[3, "maya", "👍"], [3, "theo", "👎"], [4, "jonas", "🎉"], [4, "maya", "🎉"], [4, "priya", "❤️"]] },
    { id: "!jonas", with: ["jonas"], events: [say("jonas", 7 * HOUR, "Can you send me the map?"), say("sam", 6 * HOUR, "Sent! The start is behind the station"), say("jonas", 5.8 * HOUR, "Perfect, see you there")] },
    { id: "!hike", name: "Weekend Hike", picture: "hike", with: ["maya", "jonas", "lena"], events: [say("lena", 9 * HOUR, "Weather looks great for Saturday"), say("jonas", 8 * HOUR, "9:30 at the station, bring water"), say("sam", 7.5 * HOUR, "I'm in")] },
    { id: "!priya", with: ["priya"], events: [say("priya", 26 * HOUR, "Finished the book. The ending!!"), say("sam", 25 * HOUR, "No spoilers, I'm on chapter 12")] },
    { id: "!books", name: "Book Swap", picture: "books", with: ["priya", "lena", "theo"], events: [say("theo", 2 * DAY, "Who has the one about the lighthouse?"), say("priya", 2 * DAY - HOUR, "Me, yours on Monday")] },
    { id: "!theo", with: ["theo"], events: [say("theo", 3 * DAY, "PING!!!"), say("sam", 3 * DAY - MIN, "I'm awake, I'm awake")] },
    { id: "!lena", with: ["lena"], events: [say("sam", 4 * DAY, "Thanks for the charger"), say("lena", 4 * DAY - 2 * MIN, "Any time 🙂")] }
];
const event = (room, n, type, sender, at, content, extra) => ({ type, sender, content, origin_server_ts: at, event_id: `$${room.id.slice(1)}${n}`, room_id: room.id + ":" + SERVER, ...extra });
const member = key => ({ membership: "join", displayname: P[key][1], avatar_url: "mxc://" + SERVER + "/" + key });
function joined(room) {
    const everyone = ["sam", ...room.with], start = now - 30 * DAY;
    const state = [event(room, "c", "m.room.create", id(P.sam[0]), start, { room_version: "10", creator: id(P.sam[0]) }, { state_key: "" }),
        ...everyone.map(k => event(room, "m" + k, "m.room.member", id(P[k][0]), start, member(k), { state_key: id(P[k][0]) })),
        event(room, "p", "m.room.power_levels", id(P.sam[0]), start, { users: { [id(P.sam[0])]: 100 } }, { state_key: "" })];
    if (room.name) state.push(event(room, "n", "m.room.name", id(P.sam[0]), start, { name: room.name }, { state_key: "" }), event(room, "a", "m.room.avatar", id(P.sam[0]), start, { url: "mxc://" + SERVER + "/" + room.picture }, { state_key: "" }));
    const timeline = room.events.map((e, i) => event(room, i, "m.room.message", id(P[e.who][0]), now - e.ago, e.content));
    (room.reactions || []).forEach(([i, who, key], n) => timeline.push(event(room, "r" + n, "m.reaction", id(P[who][0]), now - room.events[i].ago + MIN, { "m.relates_to": { rel_type: "m.annotation", event_id: `$${room.id.slice(1)}${i}`, key } })));
    const read = timeline[Math.max(0, room.events.length - 1 - (room.unread || 0))].event_id;
    return { state: { events: state }, timeline: { events: timeline, limited: false, prev_batch: "start" }, account_data: { events: [{ type: "m.fully_read", content: { event_id: read } }] },
        ephemeral: { events: [{ type: "m.receipt", content: { [timeline[room.events.length - 1].event_id]: { "m.read": Object.fromEntries(room.with.map(k => [id(P[k][0]), { ts: now - 5 * MIN }])) } } }] },
        summary: { "m.joined_member_count": everyone.length, "m.invited_member_count": 0 }, unread_notifications: { notification_count: room.unread || 0, highlight_count: 0 } };
}
const key = userId => Object.keys(P).find(k => id(P[k][0]) === userId);
const profile = userId => { const k = key(userId); return k ? { displayname: P[k][1], avatar_url: "mxc://" + SERVER + "/" + k, ...(status[k] ? { "org.matrix.msc4426.status": { emoji: status[k][0], text: status[k][1] } } : {}) } : users[userId.slice(1).split(":")[0]] ? { displayname: userId.slice(1, 9).toUpperCase() } : null; };

// ---- What another app would check after a sign-up ----
const canonical = v => Array.isArray(v) ? "[" + v.map(canonical).join(",") + "]" : v && typeof v === "object" ? "{" + Object.keys(v).sort().map(k => JSON.stringify(k) + ":" + canonical(v[k])).join(",") + "}" : JSON.stringify(v);
function signed(object, user, keyId) {
    const { signatures = {}, unsigned, ...rest } = object, sig = (signatures[user] || {})[keyId], pub = keyId.startsWith("ed25519:") && keyId.slice(8);
    const raw = (devices[user] && devices[user].keys[keyId]) || pub;
    if (!sig || !raw) return false;
    const k = crypto.createPublicKey({ key: Buffer.concat([Buffer.from("302a300506032b6570032100", "hex"), Buffer.from(raw, "base64")]), format: "der", type: "spki" });
    return crypto.verify(null, Buffer.from(canonical(rest)), k, Buffer.from(sig, "base64"));
}
const publicOf = o => Object.values(o.keys)[0];
function checkRecovery(user, recoveryKey) {
    const result = {}, data = account[user] || {}, k = keys[user] || {}, A = "123456789ABCDEFGHJKLMNPQRSTUVWXYZabcdefghijkmnopqrstuvwxyz";
    let n = 0n; for (const c of recoveryKey.replace(/\s/g, "")) n = n * 58n + BigInt(A.indexOf(c));
    const raw = Buffer.from(n.toString(16).padStart(70, "0"), "hex"), storage = raw.subarray(2, 34);
    result["recovery key is well formed"] = raw.length === 35 && raw[0] === 0x8b && raw[1] === 1 && raw.reduce((a, b) => a ^ b, 0) === 0;
    const open = (name, e) => { const s = Buffer.from(crypto.hkdfSync("sha256", storage, Buffer.alloc(32), name, 64)), text = Buffer.from(e.ciphertext, "base64");
        if (crypto.createHmac("sha256", s.subarray(32)).update(text).digest().compare(Buffer.from(e.mac, "base64"))) return null;
        const c = crypto.createDecipheriv("aes-256-ctr", s.subarray(0, 32), Buffer.from(e.iv, "base64")); return Buffer.concat([c.update(text), c.final()]).toString(); };
    const keyId = (data["m.secret_storage.default_key"] || {}).key, about = data["m.secret_storage.key." + keyId] || {};
    const zeros = Buffer.from(crypto.hkdfSync("sha256", storage, Buffer.alloc(32), "", 64)), c = crypto.createCipheriv("aes-256-ctr", zeros.subarray(0, 32), Buffer.from(about.iv || "", "base64"));
    result["its check value is right"] = !!about.mac && !crypto.createHmac("sha256", zeros.subarray(32)).update(Buffer.concat([c.update(Buffer.alloc(32)), c.final()])).digest().compare(Buffer.from(about.mac, "base64"));
    const fromSeed = (seed, kind) => { const p = crypto.createPrivateKey({ key: Buffer.concat([Buffer.from(kind === "x" ? "302e020100300506032b656e04220420" : "302e020100300506032b657004220420", "hex"), Buffer.from(seed, "base64")]), format: "der", type: "pkcs8" }); return crypto.createPublicKey(p).export({ format: "der", type: "spki" }).subarray(12).toString("base64").replace(/=+$/, ""); };
    for (const [name, o] of [["m.cross_signing.master", k.master_key], ["m.cross_signing.self_signing", k.self_signing_key], ["m.cross_signing.user_signing", k.user_signing_key]]) {
        const seed = data[name] && open(name, data[name].encrypted[keyId]); result[name + " opens and fits"] = !!seed && !!o && fromSeed(seed) === publicOf(o); }
    const b = data["m.megolm_backup.v1"] && open("m.megolm_backup.v1", data["m.megolm_backup.v1"].encrypted[keyId]);
    result["the backup's key opens and fits"] = !!b && !!backups[user] && fromSeed(b, "x") === backups[user].auth_data.public_key;
    const master = k.master_key && "ed25519:" + publicOf(k.master_key);
    result["master key signs the other two"] = !!master && signed(k.self_signing_key, user, master) && signed(k.user_signing_key, user, master);
    result["master key and phone sign the backup"] = !!master && signed(backups[user].auth_data, user, master) && signed(backups[user].auth_data, user, "ed25519:" + devices[user].device_id);
    result["the phone signs the master key"] = !!master && signed(k.master_key, user, "ed25519:" + devices[user].device_id);
    result["the phone is verified"] = !!k.self_signing_key && signed(devices[user], user, "ed25519:" + publicOf(k.self_signing_key));
    return result;
}

function answer(method, url, user, body) {
    const p = decodeURIComponent(url.pathname), end = s => p.endsWith(s);
    if (p === "/_matrix/client/v3/register") { // as Synapse does it with registration_requires_token
        const name = body.username, auth = body.auth || {}, steps = (session, done, more) => [401, { session, flows: [{ stages: ["m.login.registration_token", "m.login.dummy"] }], params: {}, completed: done, ...more }];
        if (name && /^\d+$/.test(name)) return [400, { errcode: "M_INVALID_USERNAME", error: "Numeric user IDs are reserved for guest users." }];
        if (name && users[name]) return [400, { errcode: "M_USER_IN_USE", error: "User ID already taken." }];
        const session = auth.session || "session" + ++count, done = sessions[session] = sessions[session] || [];
        if (!auth.type) return steps(session, []);
        if (auth.type === "m.login.registration_token" && auth.token !== "BERRY-DEMO") return steps(session, done, { errcode: "M_UNAUTHORIZED", error: "Invalid registration token" });
        done.push(auth.type);
        if (done.length < 2) return steps(session, done);
        users[name] = body.password; return [200, { user_id: id(name) }];
    }
    if (p === "/demo/check") return [200, checkRecovery(url.searchParams.get("user"), url.searchParams.get("key"))];
    if (p === "/demo/invite") { // Lena invites someone: /demo/invite?user=@...&direct=1
        const user = url.searchParams.get("user"), room = "!invite" + ++count + ":" + SERVER; invites[user] = { room, direct: url.searchParams.has("direct"), state: "new" }; return [200, { room }];
    }
    if (p === "/demo/log") return [200, log.slice(-80)];
    if (end("/login") && method === "POST") {
        const name = body.identifier.user.replace(/^@/, "").split(":")[0].toLowerCase();
        if (!users[name] || users[name] !== body.password) return [403, { errcode: "M_FORBIDDEN", error: "Invalid username or password" }];
        const token = "demo" + ++count; tokens[token] = id(name); return [200, { user_id: id(name), access_token: token, device_id: "DEMO" + count }];
    }
    if (!user) return p.startsWith("/_matrix/client/versions") ? [200, { versions: ["v1.11"] }] : [404, { errcode: "M_NOT_FOUND", error: "Not found" }];
    const invite = invites[user], ev = (n, type, sender, content, key) => ({ type, sender, content, state_key: key, origin_server_ts: Date.now(), event_id: "$" + invite.room.slice(1, 9) + n });
    const lena = invite && ev("l", "m.room.member", id(P.lena[0]), member("lena"), id(P.lena[0]));
    if (invite && end("/sync") && url.searchParams.get("since") && invite.state === "new") { invite.state = "invited";
        return [200, { next_batch: "s2", rooms: { invite: { [invite.room]: { invite_state: { events: [lena, ev("i", "m.room.member", id(P.lena[0]), { membership: "invite", ...(invite.direct ? { is_direct: true } : {}) }, user)] } } } } }]; }
    if (invite && p.includes("/join/")) { invite.state = "accepted"; return [200, { room_id: invite.room }]; }
    if (invite && end("/sync") && url.searchParams.get("since") && invite.state === "accepted") { invite.state = "joined";
        return [200, { next_batch: "s3", rooms: { join: { [invite.room]: { state: { events: [ev("c", "m.room.create", id(P.lena[0]), { room_version: "10" }, ""), lena, ev("m", "m.room.member", user, { membership: "join" }, user)] }, timeline: { events: [], limited: false, prev_batch: "start" }, summary: { "m.joined_member_count": 2 } } } } }]; }
    // Like Synapse, without "rooms" if there are none
    if (end("/sync")) return [200, { next_batch: "s1", ...(user !== id(P.sam[0]) || url.searchParams.get("since") ? {} : { rooms: { join: !url.searchParams.get("since") && user === id(P.sam[0]) ? Object.fromEntries(rooms.map(r => [r.id + ":" + SERVER, joined(r)])) : {} } }), device_one_time_keys_count: { signed_curve25519: 50 }, device_unused_fallback_key_types: ["signed_curve25519"],
        presence: { events: url.searchParams.get("since") ? [] : ["maya", "priya", "lena"].map(k => ({ type: "m.presence", sender: id(P[k][0]), content: { presence: "online", currently_active: true, last_active_ago: 1000 } })) },
        account_data: { events: url.searchParams.get("since") || user !== id(P.sam[0]) ? [] : [{ type: "m.direct", content: Object.fromEntries(rooms.filter(r => !r.name).map(r => [id(P[r.with[0]][0]), [r.id + ":" + SERVER]])) }] } }];
    let m;
    if ((m = /\/account_data\/([^/]+)$/.exec(p)) && !p.includes("/rooms/")) { const mine = account[user] = account[user] || {}; if (method === "PUT") { mine[m[1]] = body; return [200, {}]; } return mine[m[1]] ? [200, mine[m[1]]] : [404, { errcode: "M_NOT_FOUND", error: "Not found" }]; }
    if (end("/keys/upload")) { if (body.device_keys) devices[user] = body.device_keys; return [200, { one_time_key_counts: { signed_curve25519: 50 } }]; }
    if (end("/keys/device_signing/upload")) { keys[user] = body; return [200, {}]; }
    if (end("/keys/signatures/upload")) { for (const [dev, o] of Object.entries(body[user] || {})) if (devices[user] && devices[user].device_id === dev) devices[user].signatures[user] = { ...devices[user].signatures[user], ...o.signatures[user] }; return [200, { failures: {} }]; }
    if (end("/keys/query")) { const out = { device_keys: {}, master_keys: {}, self_signing_keys: {}, user_signing_keys: {} };
        for (const u of Object.keys(body.device_keys)) { out.device_keys[u] = devices[u] ? { [devices[u].device_id]: devices[u] } : {}; if (keys[u]) { out.master_keys[u] = keys[u].master_key; out.self_signing_keys[u] = keys[u].self_signing_key; if (u === user) out.user_signing_keys[u] = keys[u].user_signing_key; } } return [200, out]; }
    if (end("/room_keys/version")) { if (method === "POST") { backups[user] = { ...body, version: "1", count: 0, etag: "0" }; return [200, { version: "1" }]; } return backups[user] ? [200, backups[user]] : [404, { errcode: "M_NOT_FOUND", error: "No backup" }]; }
    if ((m = /\/profile\/([^/]+)/.exec(p))) { const f = profile(m[1]); return f ? [200, f] : [404, { errcode: "M_NOT_FOUND", error: "Profile not found" }]; }
    if (end("/createRoom")) return [200, { room_id: "!new" + ++count + ":" + SERVER }];
    if ((m = /\/rooms\/([^/:]+):[^/]+\/(.+)$/.exec(p))) { const r = rooms.find(x => x.id === m[1]), j = r && joined(r);
        if (j && /^(joined_members)$/.test(m[2])) return [200, { joined: Object.fromEntries(["sam", ...r.with].map(k => [id(P[k][0]), { display_name: P[k][1], avatar_url: "mxc://" + SERVER + "/" + k }])) }];
        if (j && m[2] === "members") return [200, { chunk: j.state.events.filter(e => e.type === "m.room.member") }];
        if (j && m[2] === "messages") return [200, { start: "start", chunk: url.searchParams.get("dir") === "b" ? j.timeline.events.slice().reverse() : [], state: [] }];
        if (j && m[2] === "state") return [200, j.state.events];
        if (j && m[2].startsWith("state/")) { const [type, sk = ""] = m[2].slice(6).split("/"), e = j.state.events.find(x => x.type === type && x.state_key === sk); return e ? [200, e.content] : [404, { errcode: "M_NOT_FOUND", error: "Not found" }]; }
        if (j && m[2].startsWith("event/")) { const e = j.timeline.events.find(x => x.event_id === m[2].slice(6)); return e ? [200, e] : [404, { errcode: "M_NOT_FOUND" }]; }
        if (method === "PUT" && m[2].startsWith("send/")) return [200, { event_id: "$sent" + ++count }];
        if (m[2].startsWith("relations/")) return [200, { chunk: [] }]; }
    if (end("/user_directory/search")) return [200, { results: Object.keys(P).filter(k => P[k][1].toLowerCase().includes(body.search_term.toLowerCase())).map(k => ({ user_id: id(P[k][0]), display_name: P[k][1] })) }];
    if (end("/whoami")) return [200, { user_id: user }];
    if (method === "GET" && /tags|pushrules/.test(p)) return [200, /tags/.test(p) ? { tags: {} } : { global: { override: [], content: [], room: [], sender: [], underride: [] } }];
    if (method === "GET") return [404, { errcode: "M_NOT_FOUND", error: "Not found" }];
    return [200, {}];
}
http.createServer((req, res) => {
    const parts = []; req.on("data", d => parts.push(d)); req.on("end", () => {
        const url = new URL(req.url, "http://demo"), media = /\/media\/.*\/([a-z]+)$/.exec(url.pathname), user = tokens[(req.headers.authorization || "").slice(7)];
        const file = media && path.join(__dirname, "demo", media[1] + ".png");
        if (file && fs.existsSync(file)) { res.writeHead(200, { "Content-Type": "image/png" }); return res.end(fs.readFileSync(file)); }
        let body = {}; try { body = JSON.parse(Buffer.concat(parts).toString() || "{}"); } catch (e) {}
        let code = 500, out = { errcode: "M_UNKNOWN", error: "The demo server failed" };
        try { [code, out] = answer(req.method, url, user, body); } catch (e) { console.log(e); }
        if (!url.pathname.startsWith("/demo/")) log.push(req.method + " " + url.pathname + " " + code);
        const send = () => { res.writeHead(code, { "Content-Type": "application/json" }); res.end(JSON.stringify(out)); };
        if (!url.pathname.endsWith("/sync") || !url.searchParams.get("since") || out.rooms) return send();
        const until = Date.now() + 25000, look = () => { if (invites[user] && /new|accepted/.test(invites[user].state)) [code, out] = answer(req.method, url, user, body); out.rooms || Date.now() > until ? send() : setTimeout(look, 500); };
        look();
    });
}).listen(8009, () => console.log("The demo server listens on port 8009"));
