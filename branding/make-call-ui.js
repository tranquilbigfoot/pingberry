// Makes the images of the call screen's slide-to-answer control, after the
// phone's own incoming call screen. Each end of the bar is ONE image with the
// rounded cap, the arc and the receiver baked in, so that the QML only has to
// put three images side by side in a stack: end, stretched middle, end. The
// knob and the ringer button are separate. Run this from the project folder:
// node branding/make-call-ui.js
const fs = require('fs'), zlib = require('zlib');

// Only what these files need: 8 bits, not interlaced, RGBA
function writePng(file, i) {
    const chunk = (type, data) => {
        const b = Buffer.alloc(12 + data.length);
        b.writeUInt32BE(data.length, 0); b.write(type, 4, 'latin1'); data.copy(b, 8);
        b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + data.length)), 8 + data.length);
        return b;
    };
    const head = Buffer.alloc(13), s = i.w * i.c, raw = Buffer.alloc((s + 1) * i.h);
    head.writeUInt32BE(i.w, 0); head.writeUInt32BE(i.h, 4); head[8] = 8; head[9] = 6;
    for (let y = 0; y < i.h; y++) i.d.copy(raw, y * (s + 1) + 1, y * s, (y + 1) * s);
    fs.writeFileSync(file, Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', head),
        chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]));
}

const img = (w, h) => ({ w, h, c: 4, d: Buffer.alloc(w * h * 4) });
const rgb = h => [1, 3, 5].map(i => parseInt(h.substr(i, 2), 16));
const cov = d => Math.max(0, Math.min(1, 0.5 - d)); // signed distance -> coverage, smoothed over 1 px

// Source-over one pixel
function blend(i, x, y, col, a) {
    if (x < 0 || y < 0 || x >= i.w || y >= i.h || a <= 0) return;
    const k = (y * i.w + x) * 4, sa = i.d[k + 3] / 255, na = a + sa * (1 - a);
    if (na <= 0) return;
    for (let j = 0; j < 3; j++) i.d[k + j] = Math.round((col[j] * a + i.d[k + j] * sa * (1 - a)) / na);
    i.d[k + 3] = Math.round(na * 255);
}

// Source-over a whole image at an offset
function blit(dst, src, ox, oy) {
    for (let y = 0; y < src.h; y++) for (let x = 0; x < src.w; x++) {
        const k = (y * src.w + x) * 4, a = src.d[k + 3] / 255;
        if (a > 0) blend(dst, ox + x, oy + y, [src.d[k], src.d[k + 1], src.d[k + 2]], a);
    }
}

function disc(i, cx, cy, r, col) {
    for (let y = 0; y < i.h; y++) for (let x = 0; x < i.w; x++) {
        const a = cov(Math.hypot(x + 0.5 - cx, y + 0.5 - cy) - r);
        if (a > 0) blend(i, x, y, col, a);
    }
}
function ring(i, cx, cy, r, half, col) {
    for (let y = 0; y < i.h; y++) for (let x = 0; x < i.w; x++) {
        const a = cov(Math.abs(Math.hypot(x + 0.5 - cx, y + 0.5 - cy) - r) - half);
        if (a > 0) blend(i, x, y, col, a);
    }
}

const TRACK = rgb('#2C2C2E'), GREEN = rgb('#33D05F'), RED = rgb('#FF2D55');
const KNOB = rgb('#8E8E93'), RING = rgb('#E5E5EA');
const DIR = 'assets/images/';

// The stretched middle of the bar: a solid color, so stretching it is invisible
writePng(DIR + 'call-cap-mid.png', (() => { const i = img(8, 150);
    for (let k = 0; k < i.d.length; k += 4) { i.d[k] = TRACK[0]; i.d[k + 1] = TRACK[1]; i.d[k + 2] = TRACK[2]; i.d[k + 3] = 255; }
    return i; })());

// The arc around one end of the bar: a ring spanning a little more than a
// half, opening inwards. Drawn in a 190x190 image with its center at (95, 95),
// which is also the center of the bar's rounded end.
function arcImg(left, col) {
    const i = img(190, 190), c = 95, r = 84, half = 3.5, EXT = 12; // degrees past the half
    for (let y = 0; y < 190; y++) for (let x = 0; x < 190; x++) {
        const px = x + 0.5 - c, py = y + 0.5 - c;
        let th = Math.atan2(py, left ? -px : px) * 180 / Math.PI; // 0 = away from the bar
        const a = cov(Math.abs(Math.hypot(px, py) - r) - half) * cov(Math.abs(th) - (90 + EXT));
        if (a > 0) blend(i, x, y, col, a);
    }
    return i;
}

// Signed distance to a box with round corners, negative inside
function box(px, py, cx, cy, hw, hh, r) {
    const dx = Math.abs(px - cx) - hw + r, dy = Math.abs(py - cy) - hh + r;
    return Math.hypot(Math.max(dx, 0), Math.max(dy, 0)) + Math.min(Math.max(dx, dy), 0) - r;
}

// The receiver, lying down as for hanging up: an arched handle, and at each end a block that
// stands across it and points inwards. Where they meet it is rounded, so that it is one piece.
// About 84 wide and 36 high around (0, 0). A signed distance.
function receiver(px, py) {
    const R = 44, CY = 33, END = 46 * Math.PI / 180, x = Math.abs(px), y = py - CY; // both halves are the same
    const angle = Math.atan2(x, -y), r = Math.hypot(x, y);
    const handle = Math.max(Math.abs(r - R) - 6.5, (angle - END) * r - 11.5); // as far as the block
    // The block, upright in its own coordinates
    const cos = Math.cos(END), sin = Math.sin(END);
    const u = x * cos + y * sin, v = -x * sin + y * cos; // along the handle, and inwards
    const block = box(u, v, 0, -R + 10.5, 11.5, 12.5, 4);
    const k = 7, h = Math.max(k - Math.abs(handle - block), 0) / k;
    return Math.min(handle, block) - h * h * k / 4;
}

// Turned by phi degrees, clockwise on the screen
function handsetImg(phi, col) {
    const i = img(110, 110), rad = phi * Math.PI / 180, cos = Math.cos(rad), sin = Math.sin(rad);
    for (let y = 0; y < 110; y++) for (let x = 0; x < 110; x++) {
        const px = x + 0.5 - 55, py = y + 0.5 - 55;
        const a = cov(receiver(px * cos + py * sin, -px * sin + py * cos));
        if (a > 0) blend(i, x, y, col, a);
    }
    return i;
}

// One end of the bar, complete: the rounded cap running into a straight
// section that meets the stretched middle, the arc around the end, and the
// receiver in the middle of it.
// The bar occupies y 20..170, so the middle strip (150 high, centered in the
// same 190-high row) meets it exactly.
function endTile(left) {
    const i = img(190, 190);
    for (let y = 0; y < 190; y++) for (let x = 0; x < 190; x++) {
        const px = x + 0.5, py = y + 0.5;
        const inCap = left ? px <= 95 : px >= 95;     // the half with the rounded end
        const capA = inCap ? cov(Math.hypot(px - 95, py - 95) - 75) : 0;
        // cov() takes a signed distance, negative inside: 20 - py and py - 170
        const runA = !inCap ? cov(20 - py) * cov(py - 170) : 0; // the straight run inwards
        const a = Math.max(capA, runA);
        if (a > 0) blend(i, x, y, TRACK, a);
    }
    blit(i, arcImg(left, left ? GREEN : RED), 0, 0);
    // The receiver, in the middle of the arc, where the knob ends up
    blit(i, handsetImg(left ? -135 : 0, left ? GREEN : RED), 40, 40);
    writePng(DIR + (left ? 'call-end-left.png' : 'call-end-right.png'), i);
}
endTile(true);
endTile(false);

// The knob: a grey disc with a light edge
const knob = img(132, 132);
disc(knob, 66, 66, 58.5, KNOB);
ring(knob, 66, 66, 61, 3, RING);
writePng(DIR + 'call-knob.png', knob);

// The button that silences the ringer: a thin circle with a bell, after the
// round buttons on the phone's own incoming call screen. The second image is
// the silenced state: a filled circle with the slashed bell cut out of it.
const GREY = rgb('#C8CED6'), DARK = rgb('#131318');

function bellIcon(i, cx, cy, col, slash) {
    const seg = (px, py, ax, ay, bx, by) => {
        const dx = bx - ax, dy = by - ay;
        const t = Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)));
        return Math.hypot(px - (ax + t * dx), py - (ay + t * dy));
    };
    for (let y = 0; y < i.h; y++) for (let x = 0; x < i.w; x++) {
        const dx = x + 0.5 - cx, dy = y + 0.5 - cy;
        // The bell's half-width at this height: dome, flared skirt, lip
        let hw = -1;
        if (dy >= -26 && dy < 4) hw = Math.sqrt(Math.max(0, 28 * 28 - (dy - 4) * (dy - 4)));
        else if (dy >= 4 && dy < 12) hw = 28 + (dy - 4) * 0.8;
        else if (dy >= 12 && dy < 17) hw = 34;
        let a = hw < 0 ? 0 : cov(Math.abs(dx) - hw) * cov(dy - 17) * cov(-26 - dy);
        a = Math.max(a, cov(Math.hypot(dx, dy - 23) - 4.5)); // the clapper
        if (slash) {
            const d = seg(dx, dy, -24, 30, 24, -30);
            a *= 1 - cov(d - 5.5); // a channel through the bell, then the slash in the same color
            blend(i, x, y, col, a);
            blend(i, x, y, col, cov(d - 2.5));
            continue;
        }
        if (a > 0) blend(i, x, y, col, a);
    }
}

const bellOn = img(110, 110);
ring(bellOn, 55, 55, 52, 2, GREY);
bellIcon(bellOn, 55, 52, GREY, false);
writePng(DIR + 'call-bell.png', bellOn);

const bellOff = img(110, 110);
disc(bellOff, 55, 55, 52, GREY);
bellIcon(bellOff, 55, 52, DARK, true);
writePng(DIR + 'call-bell-off.png', bellOff);

// The buttons over the video, after the phone's own video calls: white on dark glass, so that they can be
// read on any picture. A slash means that it is off, a light button that it is on.
const WHITE = rgb('#FFFFFF'), GLASS = rgb('#1C1C20');
function tile(name, w, shape, options) {
    const i = img(w, 92), o = options || {}, back = o.lit ? WHITE : GLASS, ink = o.ink || (o.lit ? DARK : WHITE);
    for (let y = 0; y < 92; y++) for (let x = 0; x < w; x++) {
        const px = x + 0.5 - w / 2, py = y + 0.5 - 46;
        blend(i, x, y, back, box(px, py, 0, 0, w / 2, 46, 8) < 0 ? 0.8 : 0.8 * cov(box(px, py, 0, 0, w / 2, 46, 8)));
        let a = cov(shape(px, py));
        if (o.slash) {
            const d = line(px, py, -24, 24, 24, -24);
            a = Math.max(a * (1 - cov(d - 6.5)), cov(d - 2.5));
        }
        if (a > 0) blend(i, x, y, ink, a);
    }
    writePng(DIR + name, i);
}
function line(px, py, ax, ay, bx, by) {
    const dx = bx - ax, dy = by - ay, t = Math.max(0, Math.min(1, ((px - ax) * dx + (py - ay) * dy) / (dx * dx + dy * dy)));
    return Math.hypot(px - ax - t * dx, py - ay - t * dy);
}
const microphone = (x, y) => Math.min(box(x, y, 0, -9, 8.5, 17, 8.5),
    Math.max(Math.abs(Math.hypot(x, y + 3) - 17) - 2.2, -3 - y), line(x, y, 0, 15, 0, 24) - 2.2, line(x, y, -9, 24, 9, 24) - 2.2);
const lens = (x, y) => Math.min(box(x, y, -7, 0, 19, 14, 4),
    Math.max(13 - x, x - 27, Math.abs(y) - 4 - (x - 13) * 0.6)); // the wedge at the right
const loudspeaker = (x, y) => Math.min(box(x, y, -19, 0, 6, 8, 1.5),
    Math.max(-16 - x, x + 2, Math.abs(y) - 8 - (x + 16) * 0.85),
    Math.max(Math.abs(Math.hypot(x + 4, y) - 14) - 2.2, Math.abs(y) - (x + 4) * 0.9),
    Math.max(Math.abs(Math.hypot(x + 4, y) - 24) - 2.2, Math.abs(y) - (x + 4) * 0.9));
tile('call-mic.png', 92, microphone);
tile('call-mic-off.png', 92, microphone, { lit: true, slash: true });
tile('call-camera.png', 92, lens);
tile('call-camera-off.png', 92, lens, { slash: true });
tile('call-speaker.png', 92, loudspeaker);
tile('call-speaker-on.png', 92, loudspeaker, { lit: true });
// The receiver lying down, red
tile('call-hangup.png', 140, receiver, { ink: RED });

// A sheet of every receiver rotation, to choose by eye: node branding/make-call-ui.js sheet
if (process.argv[2] === 'sheet') {
    const sheet = img(110 * 8, 110);
    for (let v = 0; v < 8; v++) {
        const one = handsetImg(v * 45, GREEN);
        for (let y = 0; y < 110; y++) for (let x = 0; x < 110; x++) {
            const k = (y * 110 + x) * 4;
            if (one.d[k + 3]) for (let j = 0; j < 4; j++) sheet.d[(y * sheet.w + v * 110 + x) * 4 + j] = one.d[k + j];
        }
    }
    writePng('branding/drafts/handset-sheet.png', sheet);
    console.log('Sheet: rotations 0, 45, 90, ... 315 degrees, left to right');
}

console.log('Call screen images written to ' + DIR);
