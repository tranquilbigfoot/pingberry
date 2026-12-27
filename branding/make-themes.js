// Makes the images and the table of colors for the chat themes, the message cards
// of the Native style, and the small icons. Run this from the
// project folder after changing THEMES: node branding/make-themes.js
// The buttons in assets/images/themes/berry are the originals for the others.
const fs = require('fs'), zlib = require('zlib');
const THEMES = [['berry', '#9A52BE'], ['blue', '#2F7FD6'], ['teal', '#12908F'], ['green', '#2F934F'],
                ['gold', '#A67C0C'], ['orange', '#CC6212'], ['pink', '#D0457F'], ['slate', '#64768C']];
const DIR = 'assets/images/themes/', BASE = [0x9A, 0x52, 0xBE];
const BUTTONS = ['btn_mic', 'btn_pause', 'btn_play', 'btn_send', 'tab_dms', 'tab_rooms', 'tab_settings'];

const rgb = h => [1, 3, 5].map(i => parseInt(h.substr(i, 2), 16));
const hex = c => '#' + c.map(v => Math.round(v).toString(16).padStart(2, '0')).join('').toUpperCase();
const mix = (a, b, t) => a.map((v, i) => v * t + b[i] * (1 - t));
const lum = c => c.map(v => (v /= 255) <= 0.03928 ? v / 12.92 : Math.pow((v + 0.055) / 1.055, 2.4))
                  .reduce((s, v, i) => s + v * [0.2126, 0.7152, 0.0722][i], 0);
const contrast = (a, b) => { const [x, y] = [lum(a), lum(b)].sort((p, q) => q - p); return (x + 0.05) / (y + 0.05); };

// Only what these files need: 8 bits, not interlaced
function readPng(file) {
    const b = fs.readFileSync(file), parts = [];
    let p = 8, head;
    while (p < b.length) {
        const n = b.readUInt32BE(p), type = b.toString('latin1', p + 4, p + 8), data = b.subarray(p + 8, p + 8 + n);
        if (type === 'IHDR') head = data;
        if (type === 'IDAT') parts.push(data);
        p += 12 + n;
    }
    const w = head.readUInt32BE(0), h = head.readUInt32BE(4), c = head[9] === 6 ? 4 : 3;
    if (head[8] !== 8 || head[12] || (head[9] !== 6 && head[9] !== 2)) throw new Error('Unsupported: ' + file);
    const raw = zlib.inflateSync(Buffer.concat(parts)), s = w * c, out = Buffer.alloc(s * h);
    for (let y = 0; y < h; y++) for (let x = 0; x < s; x++) {
        const f = raw[y * (s + 1)], l = x >= c ? out[y * s + x - c] : 0, u = y ? out[(y - 1) * s + x] : 0,
              d = x >= c && y ? out[(y - 1) * s + x - c] : 0, e = l + u - d;
        const pa = Math.abs(e - l), pb = Math.abs(e - u), pc = Math.abs(e - d);
        out[y * s + x] = raw[y * (s + 1) + 1 + x] +
            [0, l, u, (l + u) >> 1, pa <= pb && pa <= pc ? l : pb <= pc ? u : d][f];
    }
    return { w, h, c, d: out };
}
function writePng(file, i) {
    const chunk = (type, data) => {
        const b = Buffer.alloc(12 + data.length);
        b.writeUInt32BE(data.length, 0); b.write(type, 4, 'latin1'); data.copy(b, 8);
        b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + data.length)), 8 + data.length);
        return b;
    };
    const head = Buffer.alloc(13), s = i.w * i.c, raw = Buffer.alloc((s + 1) * i.h);
    head.writeUInt32BE(i.w, 0); head.writeUInt32BE(i.h, 4); head[8] = 8; head[9] = i.c === 4 ? 6 : 2;
    for (let y = 0; y < i.h; y++) i.d.copy(raw, y * (s + 1) + 1, y * s, (y + 1) * s);
    fs.writeFileSync(file, Buffer.concat([Buffer.from('89504e470d0a1a0a', 'hex'), chunk('IHDR', head),
        chunk('IDAT', zlib.deflateSync(raw, { level: 9 })), chunk('IEND', Buffer.alloc(0))]));
}
function recolor(from, to, fn) {
    const i = readPng(from);
    for (let k = 0; k < i.d.length; k += i.c)
        fn([i.d[k], i.d[k + 1], i.d[k + 2]]).forEach((v, j) => { i.d[k + j] = Math.max(0, Math.min(255, Math.round(v))); });
    writePng(to, i);
}

const WHITE = [255, 255, 255], BLACK = [0, 0, 0];
const berryBubble = { light: [0xEA, 0xDA, 0xF3], dark: [0x4B, 0x2B, 0x63] };
const CARD = { light: WHITE, dark: rgb('#282828') };

// A message card in the Native style: square, with a colored lower edge. At the corner
// below the picture the card hangs down in a point, and the edge begins next to it.
// side: 1 = right, -1 = left. Without an edge color it is the upper part of a card that
// goes on below.
function writeCard(name, card, edge, side) {
    const N = 64, END = 54, STRIP = 6, TIP = 62, POINT = 16, SUB = 4, i = { w: N, h: N, c: 4, d: Buffer.alloc(N * N * 4) };
    // Color and opacity at a point
    const at = (x, y) => {
        if (!edge) return x < 1 || x > N - 1 ? [BLACK, 0.18] : [card, 1];
        const u = side > 0 ? N - x : x; // from the side with the point
        const top = END - STRIP;
        if (y <= top || u < POINT * (TIP - y) / (TIP - top))
            return x < 1 || x > N - 1 ? [BLACK, 0.18] : [card, 1];
        if (y <= END) return [edge, 1];
        return [BLACK, Math.max(0, 0.22 * (END + 4 - y) / 4)]; // the shadow
    };
    for (let y = 0; y < N; y++) for (let x = 0; x < N; x++) {
        let sum = [0, 0, 0], alpha = 0;
        for (let k = 0; k < SUB * SUB; k++) {
            const [c, a] = at(x + (k % SUB + 0.5) / SUB, y + ((k / SUB | 0) + 0.5) / SUB);
            sum = sum.map((v, j) => v + c[j] * a);
            alpha += a;
        }
        const p = (y * N + x) * 4;
        for (let j = 0; j < 3; j++) i.d[p + j] = alpha ? Math.round(sum[j] / alpha) : 0;
        i.d[p + 3] = Math.round(255 * alpha / (SUB * SUB));
    }
    writePng(name + '.png', i);
    fs.writeFileSync(name + '.amd', '#RimCascadesAssetMetaData version=1.0\nsource: "' +
        name.split('/').pop() + '.png"\nsliceMargins: 20 20 20 20\n');
}

// Behind the title: a little darker towards the bottom
function writeHeader(name, top, bottom) {
    const i = { w: 8, h: 112, c: 4, d: Buffer.alloc(8 * 112 * 4, 255) };
    for (let y = 0; y < i.h; y++) for (let x = 0; x < i.w; x++)
        mix(bottom, top, y / (i.h - 1)).forEach((v, j) => { i.d[(y * i.w + x) * 4 + j] = Math.round(v); });
    writePng(name, i);
}

// The yellow face next to the message box in the Native style
function writeSmiley(name) {
    const N = 96, SUB = 4, i = { w: N, h: N, c: 4, d: Buffer.alloc(N * N * 4) };
    const at = (x, y) => {
        const r = Math.hypot(x - 48, y - 48), smile = Math.hypot(x - 48, y - 48);
        if (r > 40) return null;
        if (Math.hypot((x - 35) / 5, (y - 39) / 7) < 1 || Math.hypot((x - 61) / 5, (y - 39) / 7) < 1 ||
            (y > 55 && smile > 21 && smile < 26)) return rgb('#4A3200');
        return r > 38 ? rgb('#C98A00') : mix(rgb('#F5B400'), rgb('#FFE45C'), (y - 8) / 80);
    };
    for (let y = 0; y < N; y++) for (let x = 0; x < N; x++) {
        let sum = [0, 0, 0], n = 0;
        for (let k = 0; k < SUB * SUB; k++) {
            const c = at(x + (k % SUB + 0.5) / SUB, y + ((k / SUB | 0) + 0.5) / SUB);
            if (c) { sum = sum.map((v, j) => v + c[j]); n++; }
        }
        for (let j = 0; j < 3; j++) i.d[(y * N + x) * 4 + j] = n ? Math.round(sum[j] / n) : 0;
        i.d[(y * N + x) * 4 + 3] = Math.round(255 * n / (SUB * SUB));
    }
    writePng(name, i);
}

// How far a message got, and the other small marks. Each is drawn from shapes, given as
// [is this point in it, color], where later ones cover earlier ones. null clears.
function writeIcon(name, size, shapes) {
    const SUB = 6, i = { w: size, h: size, c: 4, d: Buffer.alloc(size * size * 4) };
    for (let y = 0; y < size; y++) for (let x = 0; x < size; x++) {
        let sum = [0, 0, 0], n = 0;
        for (let k = 0; k < SUB * SUB; k++) {
            // The shapes are on a grid of 56 by 56
            const px = (x + (k % SUB + 0.5) / SUB) * 56 / size, py = (y + ((k / SUB | 0) + 0.5) / SUB) * 56 / size;
            let c = null;
            for (const [inside, color] of shapes) if (inside(px, py)) c = color;
            if (c) { sum = sum.map((v, j) => v + c[j]); n++; }
        }
        for (let j = 0; j < 3; j++) i.d[(y * size + x) * 4 + j] = n ? Math.round(sum[j] / n) : 0;
        i.d[(y * size + x) * 4 + 3] = Math.round(255 * n / (SUB * SUB));
    }
    writePng('assets/images/' + name + '.png', i);
}
const box = (l, t, r, b, round) => (x, y) => {
    const dx = Math.max(l + round - x, x - r + round, 0), dy = Math.max(t + round - y, y - b + round, 0);
    return Math.hypot(dx, dy) <= round;
};
// Lines through these points
const line = (width, ...p) => (x, y) => {
    for (let i = 0; i + 3 < p.length; i += 2) {
        const dx = p[i + 2] - p[i], dy = p[i + 3] - p[i + 1];
        const t = Math.max(0, Math.min(1, ((x - p[i]) * dx + (y - p[i + 1]) * dy) / (dx * dx + dy * dy || 1)));
        if (Math.hypot(x - p[i] - t * dx, y - p[i + 1] - t * dy) <= width / 2) return true;
    }
    return false;
};
const GREY = rgb('#8E979F'), tile = box(3, 3, 53, 53, 13), hollow = box(8, 8, 48, 48, 9);

// Three dots: on its way. A tick in a frame: sent. Two ticks on green: read.
writeIcon('clock', 56, [13, 28, 43].map(x => [line(9, x, 28, x, 28), GREY]));
writeIcon('sent', 56, [[tile, GREY], [hollow, null], [line(6, 17, 29, 25, 37, 39, 20), GREY]]);
writeIcon('read', 56, [[tile, rgb('#1E9E6A')], [line(6, 10, 30, 18, 38, 32, 20), WHITE], [line(6, 27, 37, 28, 38, 45, 20), WHITE]]);
writeIcon('failed', 56, [[tile, rgb('#D9343F')], [line(7, 28, 15, 28, 31), WHITE], [line(8, 28, 42, 28, 42), WHITE]]);
// Who is there, in the list of chats
writeIcon('online', 56, [[box(8, 8, 48, 48, 20), rgb('#2EAD5B')]]);
writeIcon('away', 56, [[box(8, 8, 48, 48, 20), rgb('#F0A020')]]);
writeIcon('dot', 56, [[box(19, 19, 37, 37, 5), GREY]]);
// A page with a folded corner
const page = box(10, 4, 46, 52, 4), fold = (x, y) => x - y > 30 - 4 + 2;
writeIcon('file', 144, [[page, rgb('#64768C')], [fold, null],
    [(x, y) => x >= 32 && y <= 18 && x - y <= 28 && page(x, y), rgb('#A9B5C3')],
    [line(3.5, 18, 27, 38, 27), WHITE], [line(3.5, 18, 35, 38, 35), WHITE], [line(3.5, 18, 43, 30, 43), WHITE]]);

// Someone without a picture, as a circle, like MatrixApi::roundFace() makes the others
{
    const i = readPng('assets/images/default_avatar.png'), o = { w: i.w, h: i.h, c: 4, d: Buffer.alloc(i.w * i.h * 4) };
    for (let y = 0; y < i.h; y++) for (let x = 0; x < i.w; x++) {
        const from = (y * i.w + x) * i.c, to = (y * i.w + x) * 4;
        i.d.copy(o.d, to, from, from + 3);
        o.d[to + 3] = Math.round(255 * Math.max(0, Math.min(1, i.w / 2 - Math.hypot(x + 0.5 - i.w / 2, y + 0.5 - i.h / 2) + 0.5)));
    }
    writePng('assets/images/face.png', o);
}

// Chats in the Hub: yellow with something new, grey without. The Hub keeps a copy of each
// icon, so another look needs another file name. The old names are only for chats that it
// still lists with them, and are the originals for the shapes.
for (const k of ['dm', 'room']) {
    recolor('hub/hub_' + k + '.png', 'hub/' + k + '_unread.png', () => rgb('#FFB900'));
    recolor('hub/hub_' + k + '.png', 'hub/' + k + '_read.png', () => GREY);
    recolor('hub/hub_' + k + '.png', 'hub/hub_' + k + '.png', () => GREY);
}

writeSmiley('assets/images/btn_smiley.png');
for (const k of ['light', 'dark']) {
    writeCard('assets/images/card_mid_' + k, CARD[k], null, 0);
    writeCard('assets/images/card_out_' + k, CARD[k], rgb(k === 'light' ? '#8C9FA5' : '#6E7B82'), -1);
}
const rows = THEMES.map(([name, color]) => {
    const accent = rgb(color), berry = name === 'berry';
    // Our own bubbles in the modern style
    const light = berry ? berryBubble.light : mix(accent, WHITE, name === 'slate' ? 0.34 : 0.2); // grey needs more
    const dark  = berry ? berryBubble.dark  : mix(accent, rgb('#15191E'), 0.42);
    // The time in them: tinted, but as strong as it has to be to read it
    let t = 0.7, metaLight, metaDark;
    do { metaLight = mix(accent, [30, 30, 36], t); t -= 0.05; } while (contrast(metaLight, light) < 4.8);
    t = 0.6;
    do { metaDark = mix(accent, WHITE, t); t -= 0.05; } while (contrast(metaDark, dark) < 4.8);
    if (!berry) {
        fs.mkdirSync(DIR + name, { recursive: true });
        // Every pixel is a mix of the base color and white
        BUTTONS.forEach(b => recolor(DIR + 'berry/' + b + '.png', DIR + name + '/' + b + '.png', p =>
            mix(WHITE, accent, Math.max(0, (p[1] - BASE[1]) / (255 - BASE[1])))));
        for (const k of ['light', 'dark']) {
            const f = '/bubble_out_' + k;
            recolor(DIR + 'berry' + f + '.png', DIR + name + f + '.png', p =>
                p.map((v, j) => (k === 'light' ? light : dark)[j] + v - berryBubble[k][j]));
            fs.copyFileSync(DIR + 'berry' + f + '.amd', DIR + name + f + '.amd');
        }
    }
    for (const k of ['light', 'dark']) writeCard(DIR + name + '/card_in_' + k, CARD[k], accent, 1);
    // Someone, with a line for their status
    writeIcon('themes/' + name + '/tab_contacts', 96, [
        [box(18, 6, 38, 26, 10), accent], [box(8, 29, 48, 47, 14), accent], [box(0, 42, 56, 56, 0), null]]);
    // Two arrows, for another account
    writeIcon('themes/' + name + '/tab_switch', 96, [
        [line(6, 11, 21, 45, 21), accent], [line(6, 35, 11, 45, 21, 35, 31), accent],
        [line(6, 11, 37, 45, 37), accent], [line(6, 21, 27, 11, 37, 21, 47), accent]]);
    const top = mix(accent, WHITE, 0.94), bottom = mix(accent, BLACK, 0.8);
    writeHeader(DIR + name + '/header.png', top, bottom);
    console.log(name.padEnd(7), 'white on button', contrast(WHITE, accent).toFixed(1),
        ' on header', contrast(WHITE, top).toFixed(1), contrast(WHITE, bottom).toFixed(1),
        ' time', contrast(metaLight, light).toFixed(1), contrast(metaDark, dark).toFixed(1));
    return `    { "${name}", "${color}", "${hex(metaLight)}", "${hex(metaDark)}" }`;
});
fs.writeFileSync('src/ChatThemes.hpp', `#ifndef CHATTHEMES_HPP
#define CHATTHEMES_HPP

// Made by branding/make-themes.js, together with assets/images/themes
struct ChatTheme {
    const char *name;
    const char *accent;     // buttons, tabs and highlights
    const char *metaLight;  // the time in our own bubbles, on a bright theme
    const char *metaDark;   // and on a dark one
};

// The first is the default
static const ChatTheme CHAT_THEMES[] = {
${rows.join(',\n')}
};
static const int CHAT_THEME_COUNT = ${rows.length};

#endif
`);
