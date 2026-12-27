// Compares the objects in our QML with the descriptions of Cascades in the SDK: types,
// properties, signals and enums, and the version that each came with. Used by check-qml.js.
const fs = require("fs");

const IMPORTS = (process.env.QNX_TARGET || "C:/bbndk/ndk/target_10_3_1_995/qnx6") + "/armle-v7/usr/lib/qt4/imports/bb";
const FILES = ["cascades", "cascades/pickers.1", "cascades/datamanager.1", "system.1"].map(d => IMPORTS + "/" + d + "/plugins.qmltypes");
// Real, but not in the descriptions
const UNDESCRIBED = ["Color", "SystemDefaults", "StockCurve"];
// Lists are described as read only, though they can be filled
const LISTS = ["attachedObjects", "animations", "actions", "controls", "options", "rules", "tabs",
               "shortcuts", "gestureHandlers", "contextActions", "listItemComponents"];

const types = {}, names = {}; // by C++ name, and by QML name with versions
const count = (text, c) => text.replace(/"[^"]*"/g, "").split(c).length - 1;

function readTypes(file) {
    const lines = fs.readFileSync(file, "utf8").split(/\r?\n/);
    let now = null;
    for (let i = 0; i < lines.length; i++) {
        let m;
        if (/^ {4}Component \{/.test(lines[i])) now = { props: {}, signals: {}, methods: {}, enums: {} };
        if (!now) continue;
        if ((m = /^ {8}name: "(.*)"/.exec(lines[i]))) types[m[1]] = now;
        if ((m = /^ {8}prototype: "(.*)"/.exec(lines[i]))) now.base = m[1];
        if (/^ {8}exports: \[/.test(lines[i])) {
            let text = lines[i];
            while (!text.includes("]")) text += lines[++i];
            for (const e of text.matchAll(/"(?:[^"]*\/)?(\w+) \d+\.(\d+)"/g))
                (names[e[1]] = names[e[1]] || []).push({ version: Number(e[2]), type: now });
        }
        if ((m = /^ {8}(Property|Signal|Method|Enum) \{/.exec(lines[i]))) {
            let text = lines[i];
            while (count(text, "{") > count(text, "}")) text += "\n" + lines[++i];
            const name = /name: "([^"]*)"/.exec(text)[1], revision = /revision: (\d+)/.exec(text), type = /type: "([^"]*)"/.exec(text);
            const entry = { revision: revision ? Number(revision[1]) : 0, type: type && type[1], readOnly: /isReadonly: true/.test(text) };
            if (m[1] === "Enum") now.enums[name] = [...text.matchAll(/"(\w+)"\s*:/g)].map(e => e[1]);
            else now[{ Property: "props", Signal: "signals", Method: "methods" }[m[1]]][name] = entry;
        }
    }
}

function find(type, kind, name) {
    for (; type; type = types[type.base]) if (Object.hasOwn(type[kind], name)) return type[kind][name];
    return null;
}

function tokens(text) {
    const list = [], re = /\s+|\/\/[^\n]*|\/\*[\s\S]*?\*\/|"(?:\\.|[^"\\])*"|'(?:\\.|[^'\\])*'|[A-Za-z_$][\w$]*|\d[\w.]*|[\s\S]/g;
    let line = 1;
    for (const [s] of text.matchAll(re)) {
        if (!/^(?:\s|\/\/|\/\*)/.test(s)) list.push({ s, line });
        else if (s.includes("\n")) list.push({ s: "\n", line });
        line += s.split("\n").length - 1;
    }
    return list;
}

exports.available = () => FILES.every(f => fs.existsSync(f));

// problem(file, line, text) is called for each one
exports.check = function (files, problem) {
    FILES.forEach(readTypes);
    const own = {}, done = {}; // our own types: their file, and what is in it
    files.forEach(f => { own[f.replace(/.*\/|\.qml$/g, "")] = f; });

    function read(file) {
        const text = fs.readFileSync(file, "utf8"), list = tokens(text);
        const version = Number(/import bb\.cascades 1\.(\d)/.exec(text)[1]);
        let p = 0;
        const say = (line, what) => problem(file, line, what);
        const is = s => list[p] && list[p].s === s;
        const lines = () => { while (is("\n") || is(";")) p++; };
        const block = () => { let depth = 0; do { if (is("{")) depth++; if (is("}")) depth--; p++; } while (depth); };
        const startsObject = at => /^[A-Z]/.test(list[at].s) && list[at + 1].s === "{";

        function checkEnum(at) {
            const name = list[at].s, value = list[at + 2].s;
            if (UNDESCRIBED.includes(name) || own[name]) return;
            if (!names[name]) return say(list[at].line, "QML doesn't know " + name);
            if (!names[name].some(n => n.version <= version)) say(list[at].line, name + " is from a later version of Cascades");
            const all = [];
            for (let t = names[name][0].type; t; t = types[t.base]) all.push(...Object.values(t.enums).flat());
            if (all.length && !all.includes(value)) say(list[at].line, "there is no " + name + "." + value);
        }
        function expression() {
            let depth = 0, last = "";
            for (; p < list.length; p++) {
                const s = list[p].s;
                if (!depth && (s === ";" || s === "}")) return;
                if (!depth && s === "\n") {
                    let next = p;
                    while (list[next] && list[next].s === "\n") next++;
                    if (!list[next] || (!/^[?:+\-*\/|&=<>.,)]$/.test(list[next].s) && !/^[?:+\-*\/|&=<>,(.!]$/.test(last))) return;
                }
                if ("({[".includes(s)) depth++;
                if (")}]".includes(s)) depth--;
                if (/^[A-Z]/.test(s) && list[p + 1].s === "." && /^[A-Z]/.test(list[p + 2].s) && last !== ".") checkEnum(p);
                if (s !== "\n") last = s;
            }
        }
        function value(name) {
            while (is("\n")) p++;
            if (/^on[A-Z]/.test(name) && is("{")) return block();
            if (startsObject(p)) return object();
            if (is("[")) {
                let first = p + 1;
                while (list[first].s === "\n") first++;
                if (startsObject(first)) {
                    for (p = first; !is("]");) { if (startsObject(p)) object(); else p++; }
                    p++;
                    return;
                }
            }
            expression();
        }
        function object() {
            const name = list[p].s, line = list[p].line, me = { props: {}, signals: {}, base: null, type: null }, set = [];
            if (own[name]) {
                me.base = done[name] = done[name] || read(own[name]);
                me.type = me.base.type;
            } else if (!names[name]) {
                say(line, "QML doesn't know the type " + name);
            } else {
                const fits = names[name].filter(n => n.version <= version);
                if (!fits.length) say(line, name + " is from a later version of Cascades");
                me.type = names[name][0].type;
            }
            const known = me.type !== null;
            for (p += 2; ;) {
                lines();
                const at = list[p];
                if (!at) break;
                if (is("}")) { p++; break; }
                if (is("property")) {
                    const property = list[p + 2].s, before = find(me.type, "props", property);
                    if (before && before.revision <= version) say(at.line, name + " already has a property " + property);
                    me.props[property] = true;
                    p += 3;
                    if (is(":")) { p++; value(property); }
                } else if (is("signal")) {
                    const signal = list[p + 1].s;
                    if (find(me.type, "signals", signal) || find(me.type, "methods", signal)) say(at.line, name + " already has " + signal);
                    me.signals[signal] = true;
                    p += 2;
                    if (is("(")) { while (!is(")")) p++; p++; }
                } else if (is("function")) {
                    while (!is("{")) p++;
                    block();
                } else if (startsObject(p)) {
                    object();
                } else {
                    const path = [at.s];
                    for (p++; is("."); p += 2) path.push(list[p + 1].s);
                    while (is("\n")) p++;
                    set.push({ path, line: at.line, group: is("{") });
                    if (is("{")) block();
                    else if (is(":")) { p++; value(path[0]); }
                    else { say(at.line, "can't read this"); p++; }
                }
            }
            const has = (kind, wanted) => {
                for (let o = me; o; o = o.base) if (Object.hasOwn(o[kind], wanted)) return { revision: 0 };
                return find(me.type, kind, wanted);
            };
            for (const { path, line, group } of known ? set : []) {
                const first = path[0], handler = /^on([A-Z])(\w*)$/.exec(first);
                if (first === "id" || first === "onCreationCompleted" || /^[A-Z]/.test(first)) continue;
                if (handler) {
                    const signal = handler[1].toLowerCase() + handler[2];
                    const found = has("signals", signal) || (signal.endsWith("Changed") && has("props", signal.slice(0, -7)));
                    if (!found) say(line, name + " has no signal for " + first);
                    else if (found.revision > version) say(line, first + " is from a later version of Cascades");
                    continue;
                }
                const found = has("props", first);
                if (!found) { say(line, name + " has no property " + first); continue; }
                if (found.revision > version) say(line, first + " is from a later version of Cascades");
                if (path.length > 1) {
                    const part = types[found.type], inner = part && find(part, "props", path[1]);
                    if (part && !inner) say(line, name + " has no property " + path.join("."));
                    else if (inner && inner.revision > version) say(line, path.join(".") + " is from a later version of Cascades");
                } else if (found.readOnly && !group && !LISTS.includes(first)) {
                    say(line, first + " can't be set");
                }
            }
            return me;
        }
        while (is("\n") || is("import")) { while (!is("\n")) p++; p++; }
        return object();
    }
    for (const name of Object.keys(own)) if (!done[name]) done[name] = read(own[name]);
};
