// A piece of sound locked as LiveKit's app for browsers does it (e2ee/worker/FrameCryptor.ts)
const text = t => new TextEncoder().encode(t), c = crypto.subtle;
const raw = await c.importKey("raw", text("0123456789abcdef"), "HKDF", false, ["deriveKey"]);
const key = await c.deriveKey({ name: "HKDF", salt: text("LKFrameEncryptionKey"), hash: "SHA-256", info: new ArrayBuffer(128) }, raw, { name: "AES-GCM", length: 128 }, false, ["encrypt"]);
const iv = text("numberonce12"), head = text("x");
const inside = await c.encrypt({ name: "AES-GCM", iv, additionalData: head }, key, text("hello"));
console.log(Buffer.concat([head, Buffer.from(inside), iv, Buffer.from([12, 7])]).toString("hex"));
