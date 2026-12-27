// Makes the sounds of a call: node branding/make-ring.js
// ring.wav: two rising chimes and a pause; played again and again for an incoming call.
// ringback.wav: a soft low tone, then quiet; played again and again while an outgoing call rings.
// connected.wav: a short rising beep, played once when the call connects.
const fs = require('fs'), RATE = 22050;

function wav(samples) {
    const pcm = Buffer.alloc(samples.length * 2);
    for (let i = 0; i < samples.length; i++)
        pcm.writeInt16LE(Math.round(Math.max(-1, Math.min(1, samples[i])) * 32000), i * 2);
    const head = Buffer.alloc(44);
    head.write('RIFF', 0); head.writeUInt32LE(36 + pcm.length, 4); head.write('WAVEfmt ', 8); head.writeUInt32LE(16, 16);
    head.writeUInt16LE(1, 20); head.writeUInt16LE(1, 22); head.writeUInt32LE(RATE, 24); head.writeUInt32LE(RATE * 2, 28);
    head.writeUInt16LE(2, 32); head.writeUInt16LE(16, 34); head.write('data', 36); head.writeUInt32LE(pcm.length, 40);
    return Buffer.concat([head, pcm]);
}

function chime(seconds, notes, volume) {
    const out = new Float32Array(RATE * seconds);
    for (let i = 0; i < out.length; i++) {
        let v = 0;
        for (const [at, f] of notes) {
            const t = i / RATE - at;
            if (t >= 0) v += Math.min(1, t * 200) * Math.exp(-t * 5) * (Math.sin(2 * Math.PI * f * t) + 0.35 * Math.sin(4 * Math.PI * f * t));
        }
        out[i] = v * volume;
    }
    return out;
}

fs.mkdirSync('assets/sounds', { recursive: true });

// The incoming ring: two rising chimes and a pause (3 s)
fs.writeFileSync('assets/sounds/ring.wav', wav(chime(3,
    [[0, 659.3], [0.16, 784], [0.32, 987.8], [0.9, 659.3], [1.06, 784], [1.22, 1174.7]], 0.42)));

// The ringback: one soft low chime, then quiet (3 s, so it repeats every 3 s)
fs.writeFileSync('assets/sounds/ringback.wav', wav(chime(3,
    [[0, 440], [0.25, 554.4]], 0.22)));

// The connection beep: two quick rising notes (0.3 s)
fs.writeFileSync('assets/sounds/connected.wav', wav(chime(0.3,
    [[0, 880], [0.1, 1174.7]], 0.35)));

console.log('ring.wav, ringback.wav, connected.wav written');
