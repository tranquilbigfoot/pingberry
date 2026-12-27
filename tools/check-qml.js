// Finds mistakes in the QML files that would keep the interface from loading, as the
// compiler doesn't read them. Run it from the project folder before packaging:
//   node tools/check-qml.js
//
// It checks that the brackets match, that the JavaScript in functions and signal
// handlers can be parsed, that no id is used twice in a file, that no object sets
// a property twice, and that the images exist. qml-types.js then compares the types,
// properties, signals and enums with the SDK. What the JavaScript does isn't checked.
const fs = require("fs"), vm = require("vm"), types = require("./qml-types.js");
let problems = 0;

function problem(file, line, text) {
    problems++;
    console.log(file + ":" + line + ": " + text);
}

// The same text with comments blanked out, and with strings too if asked
function blank(text, strings) {
    return text.replace(/"(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'|\/\/[^\n]*|\/\*[\s\S]*?\*\//g, part =>
        part[0] !== "/" && !strings ? part : part.replace(/[^\n]/g, " "));
}

// An object may set each property and handler only once
function checkTwice(file, code) {
    const open = [{ qml: false }];
    let part = "", line = 1, from = 1;
    const end = () => {
        const seen = open[open.length - 1].seen;
        const m = /^\s*(?:(?:default\s+)?property\s+\w+\s+)?([A-Za-z_][\w.]*)\s*:/.exec(part);
        if (seen && m) {
            if (seen.has(m[1])) problem(file, from, m[1] + " is also set in line " + seen.get(m[1]));
            seen.set(m[1], from);
        }
        part = "";
    };
    for (const c of code) {
        if (c === "{") {
            // "Label {" and "a.b: Label {" are objects, and so are groups like "input {"
            const inside = open[open.length - 1].seen;
            const qml = /(?:^|[:\s[,])[A-Z]\w*\s*$/.test(part) || (inside && /^\s*[a-z]\w*\s*$/.test(part));
            end();
            open.push({ seen: qml ? new Map() : null });
            from = line;
        } else if (c === "}") {
            end();
            open.pop();
        } else if (c === "\n" || c === ";") {
            end();
            if (c === "\n") line++;
            from = line;
        } else part += c;
    }
}

function check(file) {
    const text = fs.readFileSync(file, "utf8").replace(/\r\n/g, "\n");
    const code = blank(text, true), plain = blank(text, false);
    const lineOf = at => text.slice(0, at).split("\n").length;

    const open = [], ends = new Map();
    for (let i = 0; i < code.length; i++) {
        if ("{[(".includes(code[i])) open.push(i);
        else if ("}])".includes(code[i])) {
            const start = open.pop();
            if (start === undefined || "{[(".indexOf(code[start]) !== "}])".indexOf(code[i])) {
                problem(file, lineOf(i), "unexpected " + code[i] +
                        (start === undefined ? "" : ", for " + code[start] + " in line " + lineOf(start)));
                return;
            }
            ends.set(start, i);
        }
    }
    if (open.length) return problem(file, lineOf(open[open.length - 1]), code[open[open.length - 1]] + " is never closed");

    let scripts = 0;
    for (const m of code.matchAll(/\bfunction\b\s*\w*\s*\([^)]*\)\s*\{|\bon[A-Z]\w*\s*:\s*\{/g)) {
        const start = m.index + m[0].length - 1, block = plain.slice(start, ends.get(start) + 1);
        const isFunction = m[0].startsWith("function");
        try {
            new vm.Script(isFunction ? "(" + plain.slice(m.index, start) + block + ")" : "(function() " + block + ")");
            scripts++;
        } catch (e) {
            problem(file, lineOf(m.index), e.message);
        }
        // Not in the JavaScript of Qt 4.8, though Node.js accepts it
        const modern = /=>|\b(?:let|const)\s+\w+\s*=/.exec(code.slice(start, ends.get(start)));
        if (modern) problem(file, lineOf(start + modern.index), "too modern for BB10: " + modern[0]);
    }

    const ids = new Map();
    for (const m of plain.matchAll(/(?:^|[{;])[ \t]*id:[ \t]*(\w+)/gm)) {
        if (ids.has(m[1])) problem(file, lineOf(m.index + 1), "id " + m[1] + " is also in line " + ids.get(m[1]));
        ids.set(m[1], lineOf(m.index + 1));
    }
    checkTwice(file, code);
    // Names that are put together while the app runs are left out
    for (const m of plain.matchAll(/"asset:\/\/\/([^"]+\.\w+)"/g)) {
        if (!fs.existsSync("assets/" + m[1])) problem(file, lineOf(m.index), "no such file: assets/" + m[1]);
    }
    console.log(file + ": " + scripts + " scripts, " + ids.size + " ids");
}

const files = fs.readdirSync("assets").filter(f => f.endsWith(".qml")).map(f => "assets/" + f);
files.forEach(check);
if (!problems) {
    if (types.available()) types.check(files, problem);
    else problem("tools/qml-types.js", 1, "the SDK was not found, so types and properties are not checked. Set QNX_TARGET.");
}
console.log(problems ? problems + " problem(s)" : "No problems found");
process.exitCode = problems ? 1 : 0;
