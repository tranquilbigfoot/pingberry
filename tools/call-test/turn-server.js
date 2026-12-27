// A small TURN server (RFC 5766) for trying the relay on this PC, UDP only.
//   node tools/call-test/turn-server.js [port] [user] [password] [realm]
// Supports Allocate, Refresh, CreatePermission, ChannelBind, Send/Data and ChannelData.
// Long-term credentials: the key for MESSAGE-INTEGRITY is MD5 of "user:realm:password".
const dgram = require('dgram'), crypto = require('crypto');

const PORT = parseInt(process.argv[2] || '3478', 10);
const USER = process.argv[3] || 'test';
const PASSWORD = process.argv[4] || 'testpass';
const REALM = process.argv[5] || 'pingberry.test';
const LIFETIME = 600; // seconds
const PERMISSION_LIFETIME = 300;

// A bad network, in each direction: NET_LOSS percent of the packets get lost, and only NET_KBIT
// kbit/s get through, where up to 0.4 s wait and the rest is dropped. From NET_FROM to NET_TO, in
// seconds after the first packet.
const LOSS = +process.env.NET_LOSS || 0, KBIT = +process.env.NET_KBIT || 0, FROM = +process.env.NET_FROM || 0, TO = +process.env.NET_TO || 1e9;
let began = 0;
function network(alloc, size, deliver) {
    const now = Date.now();
    if (!began) began = now;
    const t = (now - began) / 1000;
    if (t < FROM || t > TO) return deliver();
    if (Math.random() * 100 < LOSS) return;
    if (!KBIT) return deliver();
    const free = Math.max(alloc.free || 0, now);
    if (free - now > 400) return;
    alloc.free = free + size * 8 / KBIT;
    setTimeout(() => { try { deliver(); } catch { /* the call is over */ } }, alloc.free - now);
}

const COOKIE = Buffer.from([0x21, 0x12, 0xA4, 0x42]);
const KEY = crypto.createHash('md5').update(`${USER}:${REALM}:${PASSWORD}`).digest();

// STUN message types
const BINDING = 0x0001, BINDING_OK = 0x0101;
const ALLOCATE = 0x0003, ALLOCATE_OK = 0x0103, ALLOCATE_ERR = 0x0113;
const REFRESH = 0x0004, REFRESH_OK = 0x0104;
const SEND = 0x0016, DATA = 0x0017;
const PERMISSION = 0x0008, PERMISSION_OK = 0x0108;
const CHANNEL_BIND = 0x0009, CHANNEL_BIND_OK = 0x0109;

// Attributes
const USERNAME = 0x0006, INTEGRITY = 0x0008, ERROR_CODE = 0x0009;
const CHANNEL_NUMBER = 0x000C, LIFETIME_ATTR = 0x000D;
const PEER = 0x0012, DATA_ATTR = 0x0013, REALM_ATTR = 0x0014, NONCE = 0x0015;
const RELAYED = 0x0016, REQUESTED_TRANSPORT = 0x0019;
const MAPPED = 0x0020, FINGERPRINT = 0x8028;

const socket = dgram.createSocket('udp4');
const allocations = new Map(); // key: client address "ip:port" -> allocation
const nonces = new Map();      // nonce -> creation time

function addrKey(rinfo) { return `${rinfo.address}:${rinfo.port}`; }

function attribute(type, value) {
    const padding = (4 - value.length % 4) % 4;
    const out = Buffer.alloc(4 + value.length + padding);
    out.writeUInt16BE(type, 0);
    out.writeUInt16BE(value.length, 2);
    value.copy(out, 4);
    return out;
}

function buildStun(type, id, attributes, key) {
    let body = Buffer.concat(attributes);
    if (key) {
        // MESSAGE-INTEGRITY covers the header with the length including the INTEGRITY attribute (24 bytes)
        const header = Buffer.alloc(20);
        header.writeUInt16BE(type, 0);
        header.writeUInt16BE(body.length + 24, 2);
        COOKIE.copy(header, 4);
        id.copy(header, 8);
        const hmac = crypto.createHmac('sha1', key).update(Buffer.concat([header, body])).digest();
        body = Buffer.concat([body, attribute(INTEGRITY, hmac)]);
        // FINGERPRINT covers the header with the length including FINGERPRINT (8 bytes)
        const header2 = Buffer.alloc(20);
        header2.writeUInt16BE(type, 0);
        header2.writeUInt16BE(body.length + 8, 2);
        COOKIE.copy(header2, 4);
        id.copy(header2, 8);
        const crc = crc32(Buffer.concat([header2, body])) ^ 0x5354554E;
        const fp = Buffer.alloc(4); fp.writeUInt32BE(crc >>> 0, 0);
        body = Buffer.concat([body, attribute(FINGERPRINT, fp)]);
    }
    const header = Buffer.alloc(20);
    header.writeUInt16BE(type, 0);
    header.writeUInt16BE(body.length, 2);
    COOKIE.copy(header, 4);
    id.copy(header, 8);
    return Buffer.concat([header, body]);
}

function crc32(buf) {
    let crc = 0xFFFFFFFF;
    for (let i = 0; i < buf.length; i++) {
        crc ^= buf[i];
        for (let k = 0; k < 8; k++) crc = crc >>> 1 ^ (crc & 1 ? 0xEDB88320 : 0);
    }
    return ~crc >>> 0;
}

function parseAttributes(data) {
    const attrs = new Map();
    let signedTo = -1;
    for (let at = 20; at + 4 <= data.length; ) {
        const type = data.readUInt16BE(at), size = data.readUInt16BE(at + 2);
        if (at + 4 + size > data.length) break;
        if (type === INTEGRITY && signedTo < 0) signedTo = at;
        else if (signedTo >= 0 && type !== FINGERPRINT) break;
        attrs.set(type, data.slice(at + 4, at + 4 + size));
        at += 4 + size + (4 - size % 4) % 4;
    }
    return { attrs, signedTo };
}

function verifyIntegrity(data, signedTo, key) {
    if (signedTo < 0) return false;
    const sent = data.slice(signedTo + 4, signedTo + 24);
    const header = Buffer.alloc(20);
    data.copy(header, 0, 0, 20);
    header.writeUInt16BE(signedTo + 24 - 20, 2); // length up to and including INTEGRITY
    const expected = crypto.createHmac('sha1', key).update(Buffer.concat([header, data.slice(20, signedTo)])).digest();
    return sent.equals(expected);
}

function xorAddress(ip, port) {
    const out = Buffer.alloc(8);
    out[0] = 0; out[1] = 0x01; // IPv4
    out.writeUInt16BE(port ^ 0x2112, 2);
    const parts = ip.split('.').map(Number);
    const ipNum = ((parts[0] << 24) | (parts[1] << 16) | (parts[2] << 8) | parts[3]) >>> 0;
    out.writeUInt32BE((ipNum ^ 0x2112A442) >>> 0, 4);
    return out;
}

function readXorAddress(buf) {
    if (buf.length < 8 || buf[1] !== 0x01) return null;
    const port = buf.readUInt16BE(2) ^ 0x2112;
    const ipNum = (buf.readUInt32BE(4) ^ 0x2112A442) >>> 0;
    const ip = `${ipNum >>> 24}.${(ipNum >>> 16) & 255}.${(ipNum >>> 8) & 255}.${ipNum & 255}`;
    return { ip, port };
}

function sendError(rinfo, type, id, code, reason, withRealm) {
    const attrs = [];
    const err = Buffer.alloc(4 + reason.length);
    err[2] = Math.floor(code / 100); // error class
    err[3] = code % 100;             // error number
    err.write(reason, 4);
    attrs.push(attribute(ERROR_CODE, err));
    if (withRealm) {
        attrs.push(attribute(REALM_ATTR, Buffer.from(REALM)));
        const nonce = crypto.randomBytes(16).toString('hex');
        nonces.set(nonce, Date.now());
        attrs.push(attribute(NONCE, Buffer.from(nonce)));
    }
    const out = buildStun(type, id, attrs, null);
    socket.send(out, rinfo.port, rinfo.address);
}

// The relay socket: one per allocation, sends to peers and receives from them
const relays = new Map(); // key: client "ip:port" -> { socket, port, address }

function getAllocation(rinfo) {
    return allocations.get(addrKey(rinfo));
}

socket.on('message', (data, rinfo) => {
    if (data.length < 4) return;
    const key = addrKey(rinfo);

    // ChannelData: the first two bits are 01, so the first byte is 0x40 to 0x7F
    if (data[0] >= 0x40 && data[0] < 0x80) {
        const alloc = getAllocation(rinfo);
        if (!alloc) return;
        const channel = data.readUInt16BE(0);
        const size = data.readUInt16BE(2);
        if (data.length < 4 + size) return;
        const peerKey = alloc.channels.get(channel);
        if (!peerKey) return;
        const [peerIp, peerPort] = peerKey.split(':');
        if (alloc.permissions.has(peerKey) && alloc.permissions.get(peerKey) > Date.now()) {
            const part = Buffer.from(data.slice(4, 4 + size));
            network(alloc, size, () => alloc.relay.send(part, parseInt(peerPort, 10), peerIp, () => {}));
        }
        return;
    }

    if (data.length < 20) return;
    const type = data.readUInt16BE(0);
    const id = data.slice(8, 20);

    if (type === BINDING) {
        // STUN Binding: answer with the mapped address, so the client can learn its outside address
        const attrs = [attribute(MAPPED, xorAddress(rinfo.address, rinfo.port))];
        socket.send(buildStun(BINDING_OK, id, attrs, null), rinfo.port, rinfo.address);
        return;
    }

    if (type === ALLOCATE) {
        const { attrs, signedTo } = parseAttributes(data);
        const hasAuth = attrs.has(USERNAME);
        if (!hasAuth) {
            sendError(rinfo, ALLOCATE_ERR, id, 401, 'Unauthorized', true);
            return;
        }
        // Check the login
        const username = attrs.get(USERNAME).toString();
        const realm = attrs.get(REALM_ATTR) ? attrs.get(REALM_ATTR).toString() : '';
        const nonce = attrs.get(NONCE) ? attrs.get(NONCE).toString() : '';
        if (username !== USER || realm !== REALM || !nonces.has(nonce)) {
            sendError(rinfo, ALLOCATE_ERR, id, 401, 'Unauthorized', true);
            return;
        }
        if (!verifyIntegrity(data, signedTo, KEY)) {
            sendError(rinfo, ALLOCATE_ERR, id, 401, 'Unauthorized', true);
            return;
        }
        // Create a relay socket for this client
        const relay = dgram.createSocket('udp4');
        const allocation = {
            relay,
            relayPort: 0,
            relayAddress: '',
            lifetime: Date.now() + LIFETIME * 1000,
            permissions: new Map(), // peer "ip:port" -> expiry
            channels: new Map(),    // channel number -> peer "ip:port"
            peers: new Map(),       // peer "ip:port" -> channel number
        };
        relay.on('message', (peerData, peerInfo) => {
            // From a peer: send a Data indication to the client
            const alloc = getAllocation(rinfo);
            if (!alloc) return;
            const peerKey = `${peerInfo.address}:${peerInfo.port}`;
            if (!alloc.permissions.has(peerKey) || alloc.permissions.get(peerKey) < Date.now()) return;
            const channel = alloc.peers.get(peerKey);
            if (channel !== undefined) {
                // ChannelData
                const out = Buffer.alloc(4 + peerData.length);
                out.writeUInt16BE(channel, 0);
                out.writeUInt16BE(peerData.length, 2);
                peerData.copy(out, 4);
                socket.send(out, rinfo.port, rinfo.address);
            } else {
                // Data indication
                const attrs = [
                    attribute(PEER, xorAddress(peerInfo.address, peerInfo.port)),
                    attribute(DATA_ATTR, peerData),
                ];
                socket.send(buildStun(DATA, crypto.randomBytes(12), attrs, null), rinfo.port, rinfo.address);
            }
        });
        relay.bind(0, () => {
            allocation.relayPort = relay.address().port;
            // The address the client reached us on, so that the relayed address is reachable
            allocation.relayAddress = rinfo.address === '127.0.0.1' ? '127.0.0.1' : socket.address().address;
            if (allocation.relayAddress === '0.0.0.0') allocation.relayAddress = '127.0.0.1';
            allocations.set(key, allocation);
            relays.set(key, allocation);
            const attrs = [
                attribute(RELAYED, xorAddress(allocation.relayAddress, allocation.relayPort)),
                attribute(LIFETIME_ATTR, (() => { const b = Buffer.alloc(4); b.writeUInt32BE(LIFETIME, 0); return b; })()),
                attribute(MAPPED, xorAddress(rinfo.address, rinfo.port)),
            ];
            socket.send(buildStun(ALLOCATE_OK, id, attrs, KEY), rinfo.port, rinfo.address);
            console.log(`Allocated ${allocation.relayAddress}:${allocation.relayPort} for ${key}`);
        });
        return;
    }

    const alloc = getAllocation(rinfo);
    if (!alloc) return;

    if (type === REFRESH) {
        const { attrs, signedTo } = parseAttributes(data);
        if (!verifyIntegrity(data, signedTo, KEY)) return;
        const lifetime = attrs.has(LIFETIME_ATTR) ? attrs.get(LIFETIME_ATTR).readUInt32BE(0) : LIFETIME;
        if (lifetime === 0) {
            alloc.relay.close();
            allocations.delete(key);
            relays.delete(key);
            console.log(`Released ${key}`);
            socket.send(buildStun(REFRESH_OK, id, [], KEY), rinfo.port, rinfo.address);
            return;
        }
        alloc.lifetime = Date.now() + lifetime * 1000;
        const b = Buffer.alloc(4); b.writeUInt32BE(lifetime, 0);
        socket.send(buildStun(REFRESH_OK, id, [attribute(LIFETIME_ATTR, b)], KEY), rinfo.port, rinfo.address);
        return;
    }

    if (type === PERMISSION) {
        const { attrs, signedTo } = parseAttributes(data);
        if (!verifyIntegrity(data, signedTo, KEY)) return;
        const peer = attrs.has(PEER) ? readXorAddress(attrs.get(PEER)) : null;
        if (peer) {
            alloc.permissions.set(`${peer.ip}:${peer.port}`, Date.now() + PERMISSION_LIFETIME * 1000);
        }
        socket.send(buildStun(PERMISSION_OK, id, [], KEY), rinfo.port, rinfo.address);
        return;
    }

    if (type === CHANNEL_BIND) {
        const { attrs, signedTo } = parseAttributes(data);
        if (!verifyIntegrity(data, signedTo, KEY)) return;
        const channel = attrs.has(CHANNEL_NUMBER) ? attrs.get(CHANNEL_NUMBER).readUInt16BE(0) : 0;
        const peer = attrs.has(PEER) ? readXorAddress(attrs.get(PEER)) : null;
        if (peer && channel >= 0x4000 && channel <= 0x7FFF) {
            const peerKey = `${peer.ip}:${peer.port}`;
            alloc.channels.set(channel, peerKey);
            alloc.peers.set(peerKey, channel);
            alloc.permissions.set(peerKey, Date.now() + PERMISSION_LIFETIME * 1000);
        }
        socket.send(buildStun(CHANNEL_BIND_OK, id, [], KEY), rinfo.port, rinfo.address);
        return;
    }

    if (type === SEND) {
        const { attrs } = parseAttributes(data);
        const peer = attrs.has(PEER) ? readXorAddress(attrs.get(PEER)) : null;
        const payload = attrs.get(DATA_ATTR);
        if (peer && payload) {
            const peerKey = `${peer.ip}:${peer.port}`;
            if (alloc.permissions.has(peerKey) && alloc.permissions.get(peerKey) > Date.now()) {
                const part = Buffer.from(payload);
                network(alloc, part.length, () => alloc.relay.send(part, peer.port, peer.ip, () => {}));
            }
        }
        return; // indications are not answered
    }
});

socket.bind(PORT, '0.0.0.0', () => {
    console.log(`TURN server on 0.0.0.0:${PORT}, user "${USER}", realm "${REALM}"`);
});
