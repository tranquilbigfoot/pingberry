// Builds a font for the emoji, and the list of those to choose from. BB10 can only draw
// fonts with bitmaps (CBDT), not the newer vector ones. emoji-test.txt is Unicode's list,
// from https://unicode.org/Public/emoji/16.0/
//   node tools/make-emoji.js NotoColorEmoji.ttf emoji-test.txt assets/emoji/emoji.ttf assets/emoji/list.txt
//   node tools/make-emoji.js Twemoji-17.0.3.ttf emoji-test.txt assets/emoji/twemoji.ttf assets/emoji/twemoji.txt
// Where the fonts are from is in assets/emoji/LICENSE.txt.
//
// The font:  without its blank space, digits, # and *, which would otherwise replace the
//            real ones in every message.
// The list:  "# group" lines, each followed by its emoji without skin tones.
const fs = require("fs");
const [fontFile, list, outFont, outList] = process.argv.slice(2);
const NEWEST = 16; // the emoji version that the fonts cover

const font = fs.readFileSync(fontFile), count = font.readUInt16BE(4), tables = [];
for (let i = 0; i < count; i++) {
    const o = 12 + 16 * i, at = font.readUInt32BE(o + 8);
    tables.push({ tag: font.toString("latin1", o, o + 4), data: Buffer.from(font.subarray(at, at + font.readUInt32BE(o + 12))) });
}
const cmap = tables.find(t => t.tag === "cmap"), old = cmap.data, chars = new Set(), subs = [];
for (let i = 0; i < old.readUInt16BE(2); i++) {
    const e = 4 + 8 * i, o = old.readUInt32BE(e + 4), format = old.readUInt16BE(o);
    let data;
    if (format === 14) {
        data = old.subarray(o, o + old.readUInt32BE(o + 2));
    } else if (format === 12) {
        const groups = [];
        for (let j = 0; j < old.readUInt32BE(o + 12); j++) {
            const g = o + 16 + 12 * j, first = old.readUInt32BE(g), last = old.readUInt32BE(g + 4), glyph = old.readUInt32BE(g + 8);
            for (let c = first; c <= last; c++) {
                if (c < 0x200D) continue;
                const p = groups[groups.length - 1], id = glyph + c - first;
                if (p && p[1] === c - 1 && p[2] + c - p[0] === id) p[1] = c; else groups.push([c, c, id]);
                chars.add(c);
            }
        }
        data = Buffer.alloc(16 + 12 * groups.length);
        data.writeUInt16BE(12, 0); data.writeUInt32BE(data.length, 4); data.writeUInt32BE(groups.length, 12);
        groups.forEach((g, j) => g.forEach((v, k) => data.writeUInt32BE(v, 16 + 12 * j + 4 * k)));
    } else throw new Error("Unexpected cmap format " + format);
    subs.push({ ids: old.subarray(e, e + 4), data });
}
const head = Buffer.alloc(4 + 8 * subs.length);
head.writeUInt16BE(subs.length, 2);
let at = head.length;
subs.forEach((s, i) => { s.ids.copy(head, 4 + 8 * i); head.writeUInt32BE(at, 8 + 8 * i); at += s.data.length; });
cmap.data = Buffer.concat([head, ...subs.map(s => s.data)]);

const pad = b => Buffer.concat([b, Buffer.alloc((4 - b.length % 4) % 4)]);
const sum = b => { let s = 0; for (let i = 0; i < b.length; i += 4) s = (s + b.readUInt32BE(i)) >>> 0; return s; };
const headTable = tables.find(t => t.tag === "head").data;
headTable.writeUInt32BE(0, 8);
const dir = Buffer.alloc(12 + 16 * count);
font.copy(dir, 0, 0, 12);
at = dir.length;
tables.forEach((t, i) => {
    const o = 12 + 16 * i;
    dir.write(t.tag, o, "latin1"); dir.writeUInt32BE(sum(pad(t.data)), o + 4);
    dir.writeUInt32BE(at, o + 8); dir.writeUInt32BE(t.data.length, o + 12);
    t.at = at; at += pad(t.data).length;
});
const result = Buffer.concat([dir, ...tables.map(t => pad(t.data))]);
result.writeUInt32BE((0xB1B0AFBA - sum(result)) >>> 0, tables.find(t => t.tag === "head").at + 8);
fs.writeFileSync(outFont, result);

const lines = [];
let emoji = 0, left = 0;
for (const line of fs.readFileSync(list, "utf8").split("\n")) {
    const g = /^# group: (.*)$/.exec(line);
    if (g) { if (g[1] !== "Component") lines.push("# " + g[1]); continue; }
    const m = /^([0-9A-F ]+?)\s*; fully-qualified\s+# \S+ E([0-9.]+)/.exec(line);
    if (!m) continue;
    const cps = m[1].split(" ").map(h => parseInt(h, 16));
    if (cps.some(c => c >= 0x1F3FB && c <= 0x1F3FF)) continue;
    if (Number(m[2]) > NEWEST || cps.some(c => c !== 0xFE0F && !chars.has(c))) { left++; continue; }
    lines.push(String.fromCodePoint(...cps)); emoji++;
}
fs.writeFileSync(outList, lines.join("\n") + "\n");
console.log(chars.size + " characters in the font, " + emoji + " emoji in the list, " + left + " left out");
