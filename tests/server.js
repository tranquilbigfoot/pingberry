// A small Matrix server for the tests, which can also misbehave. Only tests/tests.cpp uses it.
//   POST /test/clear: no more faults
//   POST /test/fault {method, match, times, mode, status, body}: what the next requests get whose
//        path contains match. mode: "status" answers with status and body, "drop" closes the
//        connection, "lost" does what was asked and then closes it, "hang" never answers,
//        "cut" sends half of the answer
//   POST /test/message {room, body}: someone else writes
//   POST /test/room {room}: we are in a new room, alone and without a name
//   POST /test/event {room, type, key, content}: something about a room of /test/room changes
//   POST /test/direct {user: [room]}: the account's list of direct chats changes elsewhere
//   GET  /test/state
const http = require("http");
const ME = "@2c4e19f0:pingberry.online", FRIEND = "@friend:pingberry.online", START = 1700000000000;
let direct, rooms, faults, sent, byTxn, requests, count, waiting = [], open = new Set();

function reset() {
    direct = null; faults = []; sent = []; byTxn = {}; requests = []; count = 0; waiting = [];
    rooms = { "!plain:x": { name: "Plain", events: [] }, "!other:x": { name: "Other", events: [] }, "!secret:x": { name: "Secret", events: [], encrypted: true } };
    // Seven at a time have the same time, so that pages of 50 begin and end in the middle of them
    for (let i = 0; i < 130; i++) add("!plain:x", FRIEND, "m.room.message", { msgtype: "m.text", body: "old " + i }, START + Math.floor(i / 7) * 1000);
    add("!other:x", FRIEND, "m.room.message", { msgtype: "m.text", body: "hello" }, START);
}
function add(room, sender, type, content, at, txn, stateKey) {
    const e = { type, sender, content, room_id: room, event_id: "$e" + String(++count).padStart(5, "0"), origin_server_ts: at || Date.now(), n: count };
    if (content.redacts) e.redacts = content.redacts;
    if (txn) e.unsigned = { transaction_id: txn };
    if (stateKey !== undefined) rooms[room].own[type + " " + stateKey] = Object.assign(e, { state_key: stateKey });
    rooms[room].events.push(e);
    waiting.splice(0).forEach(f => f());
    return e;
}
const state = (id, r) => r.own ? Object.values(r.own) : [["m.room.create", { creator: ME, room_version: "10" }, ""], ["m.room.name", { name: r.name }, ""],
    ["m.room.member", { membership: "join", displayname: "Me" }, ME], ["m.room.member", { membership: "join", displayname: "Friend" }, FRIEND],
    ...(r.encrypted ? [["m.room.encryption", { algorithm: "m.megolm.v1.aes-sha2" }, ""]] : [])]
    .map(([type, content, state_key], i) => ({ type, content, state_key, sender: ME, room_id: id, event_id: "$s" + id.slice(1, 4) + i, origin_server_ts: START - 1000 }));

// A change of a room's state. key is the user ID for m.room.member.
function change(room, type, key, content) {
    add(room, key || ME, type, content, 0, undefined, key || "");
}

function setDirect(content) {
    direct = { n: ++count, content };
    waiting.splice(0).forEach(f => f());
}

// filter is only looked at for the account's own data
function sync(since, filter) {
    const own = direct && (since === null ? filter.includes('"m.direct"') : direct.n > since) ? [{ type: "m.direct", content: direct.content }] : [];
    const join = {};
    for (const [id, r] of Object.entries(rooms)) {
        const events = since === null ? r.events.slice(-1) : r.events.filter(e => e.n > since);
        if (since !== null && !events.length) continue;
        join[id] = { timeline: { events, limited: since === null && r.events.length > 1, prev_batch: "t" + (r.events.length - events.length) }, state: { events: since === null ? state(id, r) : [] },
            summary: { "m.joined_member_count": 2, "m.invited_member_count": 0 }, unread_notifications: { notification_count: 0, highlight_count: 0 }, ephemeral: { events: [] }, account_data: { events: [] } };
    }
    return { next_batch: "s" + count, rooms: { join }, account_data: { events: own }, device_one_time_keys_count: { signed_curve25519: 50 }, device_unused_fallback_key_types: ["signed_curve25519"] };
}

const uploads = {}; // by media ID
function answer(method, p, url, raw) {
    let body = {}, m; try { body = JSON.parse(raw.toString() || "{}"); } catch (e) {}
    if (p.endsWith("/login")) return [200, { user_id: ME, access_token: "SECRET-TOKEN", device_id: "TESTDEVICE" }];
    if (p.endsWith("/keys/upload")) return [200, { one_time_key_counts: { signed_curve25519: 50 } }];
    if (p.endsWith("/keys/query")) return [200, { device_keys: Object.fromEntries(Object.keys(body.device_keys || {}).map(u => [u, {}])) }];
    if (p.endsWith("/keys/claim")) return [200, { one_time_keys: {} }];
    if (p.includes("/media/") && p.endsWith("/upload")) { uploads["up" + raw.length] = raw; return [200, { content_uri: "mxc://x/up" + raw.length }]; }
    if (p.includes("/media/download/")) return [200, uploads[p.split("/").pop()] || Buffer.alloc(60000, 7)];
    if (p.endsWith("/account_data/m.direct")) {
        if (method === "PUT") setDirect(body);
        if (direct) return [200, direct.content];
    }
    if (p.includes("/pushrules")) return [200, { global: { override: [], content: [], room: [], sender: [], underride: [] } }];
    if (p.includes("/joined_rooms")) return [200, { joined_rooms: Object.keys(rooms) }];
    if ((m = /\/rooms\/([^/]+)\/(.*)$/.exec(p)) && rooms[m[1]]) {
        const r = rooms[m[1]], what = m[2];
        if (method === "PUT" && what.startsWith("send/")) {
            const [, type, txn] = what.split("/");
            if (byTxn[txn]) return [200, { event_id: byTxn[txn] }]; // the server knows this one already
            const e = add(m[1], ME, type, body, 0, txn);
            byTxn[txn] = e.event_id; sent.push({ room: m[1], txn, type, body, id: e.event_id });
            return [200, { event_id: e.event_id }];
        }
        if (what === "messages") {
            const from = url.searchParams.get("from"), end = from ? +from.slice(1) : r.events.length, begin = Math.max(0, end - (+url.searchParams.get("limit") || 10));
            return [200, { start: "t" + end, chunk: r.events.slice(begin, end).reverse(), state: [], ...(begin > 0 ? { end: "t" + begin } : {}) }];
        }
        if (what === "members") return [200, { chunk: state(m[1], r).filter(e => e.type === "m.room.member") }];
        if (what === "joined_members") return [200, { joined: { [ME]: { display_name: "Me" }, [FRIEND]: { display_name: "Friend" } } }];
        if (what.startsWith("state/")) { const e = state(m[1], r).find(s => s.type === what.split("/")[1]); return e ? [200, e.content] : [404, { errcode: "M_NOT_FOUND", error: "Not found" }]; }
    }
    if (method === "GET") return [404, { errcode: "M_NOT_FOUND", error: "Not found" }];
    return [200, {}];
}

http.createServer((req, res) => {
    const parts = []; req.on("data", d => parts.push(d)); req.on("error", () => {}); req.on("end", () => {
        const url = new URL(req.url, "http://x"), p = decodeURIComponent(url.pathname), raw = Buffer.concat(parts);
        const reply = (code, out) => { if (res.destroyed) return; const data = Buffer.isBuffer(out) ? out : Buffer.from(JSON.stringify(out)); res.writeHead(code, { "Content-Type": Buffer.isBuffer(out) ? "image/png" : "application/json", "Content-Length": data.length }); res.end(data); };
        if (p.startsWith("/test/")) {
            const body = JSON.parse(raw.toString() || "{}");
            if (p === "/test/clear") faults = [];
            if (p === "/test/fault") faults.push({ times: 1, status: 500, body: {}, ...body });
            if (p === "/test/message") add(body.room, FRIEND, "m.room.message", body.content || { msgtype: "m.text", body: body.body });
            if (p === "/test/room") {
                rooms[body.room] = { events: [], own: {} };
                change(body.room, "m.room.create", "", { creator: ME, room_version: "10" });
                change(body.room, "m.room.member", ME, { membership: "join", displayname: "Me" });
            }
            if (p === "/test/event") change(body.room, body.type, body.key, body.content);
            if (p === "/test/direct") setDirect(body);
            if (p === "/test/redact") add(body.room, ME, "m.room.redaction", { redacts: body.id });
            return reply(200, p === "/test/state" ? { sent, requests } : {});
        }
        requests.push({ at: Date.now(), method: req.method, path: p, since: url.searchParams.get("since"), filter: url.searchParams.get("filter") });
        const i = faults.findIndex(f => p.includes(f.match) && (!f.method || f.method === req.method)), fault = i >= 0 && faults[i];
        if (fault && --fault.times <= 0) faults.splice(i, 1);
        if (fault && fault.mode === "status") return reply(fault.status, fault.body);
        if (fault && fault.mode === "drop") return req.socket.destroy();
        if (fault && fault.mode === "hang") return;
        const since = url.searchParams.get("since");
        if (p.endsWith("/sync")) {
            if (!since) return reply(200, sync(null, url.searchParams.get("filter") || ""));
            const from = +since.slice(1), give = () => reply(200, sync(from));
            if (count > from) return give();
            const timer = setTimeout(give, +url.searchParams.get("timeout") || 0);
            return void waiting.push(() => { clearTimeout(timer); give(); });
        }
        const [code, out] = answer(req.method, p, url, raw);
        if (fault && fault.mode === "lost") return req.socket.destroy();
        if (fault && fault.mode === "cut") { res.writeHead(code, { "Content-Type": "image/png", "Content-Length": out.length }); res.write(out.subarray(0, out.length / 2)); return void setTimeout(() => req.socket.destroy(), 100); }
        reply(code, out);
    });
}).listen(8009, () => console.log("ready"));
reset();
