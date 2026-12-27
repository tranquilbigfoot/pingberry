#!/usr/bin/env node
/*
 * make-translations.js — extract every qsTr()/tr() string from the QML and C++
 * sources into the .ts files in translations/.
 *
 *   node tools/make-translations.js
 *
 * What it does:
 *   - Scans assets/*.qml for qsTr("...") and src/*.cpp|hpp for tr("...")
 *     (and QCoreApplication::translate("Context", "...")).
 *   - Contexts: the QML file name without its ending (main), as
 *     qsTr() in Qt 4.8 looks it up, or the C++ class name (Call).
 *   - Updates translations/MatrixClient.ts (the source catalog) and
 *     translations/MatrixClient_<locale>.ts for each locale in LOCALES.
 *   - New strings are added as unfinished; existing translations are kept;
 *     strings that disappeared from the sources are marked vanished.
 *   - Translator comments: a //: comment on the line before or after the
 *     call becomes <extracomment>; a second string argument becomes <comment>.
 *
 * After editing sources, run this, then "make release" in translations/
 * (needs the BlackBerry 10 SDK) to compile the .qm files into assets/.
 * Edit translations in Qt Linguist, or directly in the .ts files.
 */
'use strict';

const fs = require('fs');
const path = require('path');

const ROOT = path.join(__dirname, '..');
const OUT_DIR = path.join(ROOT, 'translations');
const TARGET = 'MatrixClient';
const LOCALES = ['de', 'fr', 'es_MX', 'pt_BR', 'vi'];

const QML_DIR = path.join(ROOT, 'assets');
const CPP_DIR = path.join(ROOT, 'src');

// ---------------------------------------------------------------------------
// Source scanning
// ---------------------------------------------------------------------------

// Blank out comments, regex literals and string/char literal contents (keeping
// positions and newlines) so call sites can be found without matching inside
// them. Regex literals only exist in QML/JS; C++ passes allowRegex = false.
// A '/' starts a regex when the previous significant token allows it (operator,
// opening bracket, or a keyword like return/typeof/case) and is division after
// an identifier, number, string, regex, ')' or ']'.
const REGEX_KEYWORDS = new Set(['return', 'typeof', 'case', 'in', 'of', 'new', 'delete', 'void', 'instanceof', 'do', 'else', 'yield', 'await']);

function regexAllowedAfter(prev) {
  if (prev.startsWith('word:')) return REGEX_KEYWORDS.has(prev.slice(5));
  if (prev === 'num' || prev === 'str' || prev === 're' || prev === ')' || prev === ']') return false;
  return true; // operators, ( [ { , ; : = ! & | ? + - * % ^ ~ < > and }
}

function maskSource(text, allowRegex) {
  const out = text.split('');
  let i = 0, state = 'code', quote = '';
  let lastToken = ''; // 'word:x', 'num', 'str', 're', or a punctuator char
  let inClass = false; // inside [...] of a regex
  while (i < text.length) {
    const c = text[i], n = text[i + 1];
    if (state === 'code') {
      if (c === '/' && n === '/') { state = 'line'; out[i] = out[i + 1] = ' '; i += 2; continue; }
      if (c === '/' && n === '*') { state = 'block'; out[i] = out[i + 1] = ' '; i += 2; continue; }
      if (c === '/' && allowRegex && regexAllowedAfter(lastToken)) {
        state = 'regex'; inClass = false;
        out[i] = ' '; i++;
        continue;
      }
      if (c === '"' || c === "'") { state = 'string'; quote = c; out[i] = ' '; i++; continue; }
      if (/\s/.test(c)) { i++; continue; }
      if (/[A-Za-z_$]/.test(c)) {
        let j = i;
        while (j < text.length && /[A-Za-z0-9_$]/.test(text[j])) j++;
        lastToken = 'word:' + text.slice(i, j);
        i = j;
        continue;
      }
      if (/[0-9]/.test(c)) {
        let j = i;
        while (j < text.length && /[A-Za-z0-9_$.]/.test(text[j])) j++;
        lastToken = 'num';
        i = j;
        continue;
      }
      lastToken = c;
      i++;
    } else if (state === 'line') {
      if (c === '\n') { state = 'code'; i++; continue; }
      out[i] = ' '; i++;
    } else if (state === 'block') {
      if (c === '*' && n === '/') { state = 'code'; out[i] = out[i + 1] = ' '; i += 2; continue; }
      if (c !== '\n') out[i] = ' ';
      i++;
    } else if (state === 'regex') {
      if (c === '\\') { out[i] = ' '; if (i + 1 < text.length && text[i + 1] !== '\n') out[i + 1] = ' '; i += 2; continue; }
      if (c === '[') inClass = true;
      else if (c === ']') inClass = false;
      else if (c === '/' && !inClass) {
        state = 'code'; out[i] = ' '; i++;
        while (i < text.length && /[a-z]/.test(text[i])) { out[i] = ' '; i++; } // flags
        lastToken = 're';
        continue;
      }
      if (c !== '\n') out[i] = ' ';
      i++;
    } else { // string
      if (c === '\\') { out[i] = ' '; if (i + 1 < text.length && text[i + 1] !== '\n') out[i + 1] = ' '; i += 2; continue; }
      if (c === quote) { state = 'code'; out[i] = ' '; i++; lastToken = 'str'; continue; }
      if (c !== '\n') out[i] = ' ';
      i++;
    }
  }
  return out.join('');
}

function decodeEscapes(raw) {
  return raw.replace(/\\(u[0-9a-fA-F]{4}|x[0-9a-fA-F]{2}|n|t|r|"|'|\\|0)/g, (m, g) => {
    switch (g[0]) {
      case 'u': return String.fromCharCode(parseInt(g.slice(1), 16));
      case 'x': return String.fromCharCode(parseInt(g.slice(1), 16));
      case 'n': return '\n';
      case 't': return '\t';
      case 'r': return '\r';
      case '0': return '\0';
      default: return g;
    }
  });
}

// Parse the argument list of a call whose opening paren is at `open` (index in
// text). Returns { args: [string], end } where args are the raw top-level
// argument texts, or null if unbalanced.
function parseArgs(text, masked, open) {
  let depth = 0, i = open, argStart = open + 1;
  const args = [];
  for (; i < text.length; i++) {
    const c = masked[i];
    if (c === '(') depth++;
    else if (c === ')') {
      depth--;
      if (depth === 0) { args.push(text.slice(argStart, i)); return { args, end: i }; }
    } else if (c === ',' && depth === 1) {
      args.push(text.slice(argStart, i));
      argStart = i + 1;
    }
  }
  return null;
}

// All string literals in a raw argument text, with their decoded values.
function literalsIn(argText) {
  const re = /"((?:[^"\\]|\\.)*)"/g;
  const out = [];
  let m;
  while ((m = re.exec(argText))) out.push({ raw: m[0], value: decodeEscapes(m[1]), index: m.index });
  return out;
}

// First argument as a single source string: one literal, or adjacent literals
// separated only by whitespace (C++ concatenation). Null if it is not a
// plain literal (e.g. a variable), which we cannot extract.
function sourceFromArg(argText) {
  const lits = literalsIn(argText);
  if (lits.length === 0) return null;
  // everything before, between and after the literals must be whitespace
  let rest = argText;
  for (const l of lits) rest = rest.replace(l.raw, '');
  if (rest.trim() !== '') return null;
  return lits.map(l => l.value).join('');
}

function lineOf(text, pos) {
  let line = 1;
  for (let i = 0; i < pos; i++) if (text[i] === '\n') line++;
  return line;
}

// A //: translator comment on the same line (after the call) or the line before.
function translatorComment(text, pos, end) {
  const lineStart = text.lastIndexOf('\n', pos) + 1;
  const lineEnd = text.indexOf('\n', end);
  const sameLine = text.slice(end, lineEnd === -1 ? text.length : lineEnd);
  let m = sameLine.match(/\/\/:\s*(.+)$/);
  if (m) return m[1].trim();
  const prevEnd = lineStart - 1;
  const prevStart = text.lastIndexOf('\n', prevEnd - 1) + 1;
  const prevLine = text.slice(prevStart, prevEnd);
  m = prevLine.match(/^\s*\/\/:\s*(.+)$/);
  return m ? m[1].trim() : null;
}

function scanQml(file) {
  const full = path.join(ROOT, file);
  const text = fs.readFileSync(full, 'utf8');
  const masked = maskSource(text, true);
  const messages = [];
  const re = /(?<![A-Za-z0-9_$])qsTr\s*\(/g;
  let m;
  while ((m = re.exec(masked))) {
    const open = masked.indexOf('(', m.index);
    const parsed = parseArgs(text, masked, open);
    if (!parsed) { console.warn(`WARN unbalanced qsTr() in ${file} line ${lineOf(text, m.index)}`); continue; }
    const source = sourceFromArg(parsed.args[0] || '');
    if (source === null) {
      console.warn(`WARN qsTr() first argument is not a plain literal in ${file} line ${lineOf(text, m.index)}`);
      re.lastIndex = parsed.end + 1;
      continue;
    }
    const disambiguation = parsed.args.length > 1 ? sourceFromArg(parsed.args[1]) : null;
    if (parsed.args.length > 2) console.warn(`WARN qsTr() with 3+ arguments (numerus not supported) in ${file} line ${lineOf(text, m.index)}`);
    messages.push({
      context: path.basename(file, '.qml'),
      source,
      comment: disambiguation || undefined,
      extracomment: translatorComment(text, m.index, parsed.end) || undefined,
      location: { filename: file, line: lineOf(text, m.index) },
    });
    re.lastIndex = parsed.end + 1;
  }
  return messages;
}

function scanCpp(file) {
  const full = path.join(ROOT, file);
  const text = fs.readFileSync(full, 'utf8');
  const masked = maskSource(text, false);

  // Member function definitions with their brace ranges, so every tr() call
  // is attributed to the class of the function that encloses it (a plain
  // "nearest Class::method(" match would be fooled by static calls like
  // BackupCrypto::decodeRecoveryKey(...) inside the function body).
  const ranges = [];
  const defRe = /(?:^|\n)[ \t]*(?:[A-Za-z_][\w:<>,*&]*[ \t]+)*?([A-Za-z_]\w*)::(~?[A-Za-z_]\w*)[ \t]*\([^;{}]*\)[^;{]*\{/g;
  let dm;
  while ((dm = defRe.exec(masked))) {
    const openBrace = masked.indexOf('{', dm.index + dm[0].length - 1);
    let depth = 1, j = openBrace + 1;
    for (; j < masked.length && depth > 0; j++) {
      if (masked[j] === '{') depth++;
      else if (masked[j] === '}') depth--;
    }
    ranges.push({ start: dm.index, end: j, cls: dm[1] });
  }

  const contextAt = (pos) => {
    for (const r of ranges) if (pos >= r.start && pos < r.end) return r.cls;
    return '';
  };

  const messages = [];
  const re = /(?<![A-Za-z0-9_:.])tr\s*\(/g;
  let m;
  while ((m = re.exec(masked))) {
    const open = masked.indexOf('(', m.index);
    const parsed = parseArgs(text, masked, open);
    if (!parsed) { console.warn(`WARN unbalanced tr() in ${file} line ${lineOf(text, m.index)}`); continue; }
    const source = sourceFromArg(parsed.args[0] || '');
    if (source === null) {
      console.warn(`WARN tr() first argument is not a plain literal in ${file} line ${lineOf(text, m.index)}`);
      re.lastIndex = parsed.end + 1;
      continue;
    }
    const cls = contextAt(m.index);
    if (!cls) console.warn(`WARN tr() outside a member function in ${file} line ${lineOf(text, m.index)}`);
    const disambiguation = parsed.args.length > 1 ? sourceFromArg(parsed.args[1]) : null;
    if (parsed.args.length > 2) console.warn(`WARN tr() with 3+ arguments (numerus not supported) in ${file} line ${lineOf(text, m.index)}`);
    messages.push({
      context: cls,
      source,
      comment: disambiguation || undefined,
      extracomment: translatorComment(text, m.index, parsed.end) || undefined,
      location: { filename: file, line: lineOf(text, m.index) },
    });
    re.lastIndex = parsed.end + 1;
  }

  // QCoreApplication::translate("Context", "source") and
  // QT_TRANSLATE_NOOP("Context", "source") (the latter marks literals in
  // static tables; the runtime lookup happens through a tr(variable) call)
  const tre = /(?:QCoreApplication::translate|QT_TRANSLATE_NOOP)\s*\(/g;
  let tm;
  while ((tm = tre.exec(masked))) {
    const open = masked.indexOf('(', tm.index);
    const parsed = parseArgs(text, masked, open);
    if (!parsed || parsed.args.length < 2) continue;
    const cls = sourceFromArg(parsed.args[0]);
    const source = sourceFromArg(parsed.args[1]);
    if (cls === null || source === null) {
      console.warn(`WARN QCoreApplication::translate with non-literal arguments in ${file} line ${lineOf(text, tm.index)}`);
      continue;
    }
    messages.push({
      context: cls,
      source,
      extracomment: translatorComment(text, tm.index, parsed.end) || undefined,
      location: { filename: file, line: lineOf(text, tm.index) },
    });
    tre.lastIndex = parsed.end + 1;
  }
  return messages;
}

// ---------------------------------------------------------------------------
// .ts reading and writing
// ---------------------------------------------------------------------------

function xmlEscape(s) {
  return s.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;');
}
function xmlUnescape(s) {
  return s.replace(/&lt;/g, '<').replace(/&gt;/g, '>').replace(/&quot;/g, '"').replace(/&apos;/g, "'").replace(/&amp;/g, '&');
}

// Parse an existing .ts file into a map keyed by context + \u0000 + source.
// Returns null if the file exists but could not be understood (do not overwrite).
function readTs(file) {
  if (!fs.existsSync(file)) return { ok: true, messages: new Map() };
  const text = fs.readFileSync(file, 'utf8');
  const messages = new Map();
  const contextRe = /<context>([\s\S]*?)<\/context>/g;
  let cm;
  while ((cm = contextRe.exec(text))) {
    const body = cm[1];
    const nameMatch = body.match(/<name>([\s\S]*?)<\/name>/);
    if (!nameMatch) return { ok: false, reason: 'context without <name>' };
    const context = xmlUnescape(nameMatch[1]);
    const msgRe = /<message\b([^>]*)>([\s\S]*?)<\/message>/g;
    let mm;
    while ((mm = msgRe.exec(body))) {
      const attrs = mm[1], mbody = mm[2];
      const sourceMatch = mbody.match(/<source>([\s\S]*?)<\/source>/);
      if (!sourceMatch) return { ok: false, reason: 'message without <source>' };
      const source = xmlUnescape(sourceMatch[1]);
      const transMatch = mbody.match(/<translation\b([^>]*)>([\s\S]*?)<\/translation>/);
      const commentMatch = mbody.match(/<comment>([\s\S]*?)<\/comment>/);
      const extraMatch = mbody.match(/<extracomment>([\s\S]*?)<\/extracomment>/);
      const locs = [];
      const locRe = /<location\b([^>]*)\/>/g;
      let lm;
      while ((lm = locRe.exec(mbody))) {
        const fn = lm[1].match(/filename="([^"]*)"/);
        const ln = lm[1].match(/line="(\d+)"/);
        if (fn) locs.push({ filename: fn[1], line: ln ? parseInt(ln[1], 10) : 0 });
      }
      const key = context + '\u0000' + source;
      messages.set(key, {
        context, source,
        translation: transMatch ? xmlUnescape(transMatch[2]) : '',
        unfinished: transMatch ? /type="unfinished"/.test(transMatch[1]) : true,
        vanished: transMatch ? /type="vanished"/.test(transMatch[1]) : false,
        numerus: /numerus="yes"/.test(attrs),
        comment: commentMatch ? xmlUnescape(commentMatch[1]) : undefined,
        extracomment: extraMatch ? xmlUnescape(extraMatch[1]) : undefined,
        locations: locs,
      });
    }
  }
  return { ok: true, messages };
}

function writeTs(file, language, contexts) {
  let out = '<?xml version="1.0" encoding="utf-8"?>\n<!DOCTYPE TS>\n';
  out += `<TS version="2.0"${language ? ` language="${language}"` : ''}>\n`;
  for (const ctx of contexts) {
    out += '<context>\n';
    out += `    <name>${xmlEscape(ctx.name)}</name>\n`;
    for (const msg of ctx.messages) {
      out += '    <message>\n';
      for (const loc of msg.locations) {
        out += `        <location filename="${xmlEscape(loc.filename)}" line="${loc.line}"/>\n`;
      }
      if (msg.comment) out += `        <comment>${xmlEscape(msg.comment)}</comment>\n`;
      if (msg.extracomment) out += `        <extracomment>${xmlEscape(msg.extracomment)}</extracomment>\n`;
      out += `        <source>${xmlEscape(msg.source)}</source>\n`;
      if (msg.translation) {
        out += `        <translation${msg.vanished ? ' type="vanished"' : ''}>${xmlEscape(msg.translation)}</translation>\n`;
      } else {
        out += `        <translation type="${msg.vanished ? 'vanished' : 'unfinished'}"></translation>\n`;
      }
      out += '    </message>\n';
    }
    out += '</context>\n';
  }
  out += '</TS>\n';
  fs.writeFileSync(file, out);
}

// ---------------------------------------------------------------------------
// Main
// ---------------------------------------------------------------------------

function main() {
  const qmlFiles = fs.readdirSync(QML_DIR).filter(f => f.endsWith('.qml')).map(f => 'assets/' + f).sort();
  const cppFiles = fs.readdirSync(CPP_DIR).filter(f => f.endsWith('.cpp') || f.endsWith('.hpp')).map(f => 'src/' + f).sort();

  const scanned = new Map(); // key -> message (merged locations)
  const addMessage = (msg) => {
    const key = msg.context + '\u0000' + msg.source;
    const existing = scanned.get(key);
    if (existing) {
      if (!existing.locations.some(l => l.filename === msg.location.filename && l.line === msg.location.line)) {
        existing.locations.push(msg.location);
      }
      if (msg.extracomment && !existing.extracomment) existing.extracomment = msg.extracomment;
      if (msg.comment && !existing.comment) existing.comment = msg.comment;
    } else {
      scanned.set(key, { ...msg, locations: [msg.location] });
    }
  };

  for (const f of qmlFiles) scanQml(f).forEach(addMessage);
  for (const f of cppFiles) scanCpp(f).forEach(addMessage);

  // Group by context, ordered by first location
  const byContext = new Map();
  for (const msg of scanned.values()) {
    if (!byContext.has(msg.context)) byContext.set(msg.context, []);
    byContext.get(msg.context).push(msg);
  }
  const contexts = [...byContext.entries()]
    .map(([name, messages]) => ({
      name,
      messages: messages.sort((a, b) =>
        a.locations[0].filename.localeCompare(b.locations[0].filename) || a.locations[0].line - b.locations[0].line),
    }))
    .sort((a, b) => a.name.localeCompare(b.name));

  const targets = [{ file: path.join(OUT_DIR, TARGET + '.ts'), language: null }]
    .concat(LOCALES.map(l => ({ file: path.join(OUT_DIR, `${TARGET}_${l}.ts`), language: l })));

  let total = 0;
  for (const t of targets) {
    const existing = readTs(t.file);
    if (!existing.ok) {
      console.error(`ERROR: cannot parse ${path.basename(t.file)} (${existing.reason}); leaving it untouched.`);
      process.exitCode = 1;
      continue;
    }
    const outContexts = contexts.map(ctx => ({
      name: ctx.name,
      messages: ctx.messages.map(msg => {
        const key = msg.context + '\u0000' + msg.source;
        const old = existing.messages.get(key);
        total++;
        return {
          source: msg.source,
          comment: msg.comment || (old && old.comment),
          extracomment: msg.extracomment || (old && old.extracomment),
          locations: msg.locations,
          translation: old && !old.vanished ? old.translation : '',
          vanished: false,
        };
      }),
    }));
    // Keep disappeared strings as vanished so their translations are not lost
    let vanished = 0;
    for (const [key, old] of existing.messages) {
      if (scanned.has(key)) continue;
      const ctxName = old.context;
      let ctx = outContexts.find(c => c.name === ctxName);
      if (!ctx) { ctx = { name: ctxName, messages: [] }; outContexts.push(ctx); }
      ctx.messages.push({
        source: old.source,
        comment: old.comment,
        extracomment: old.extracomment,
        locations: old.locations,
        translation: old.translation,
        vanished: true,
      });
      vanished++;
    }
    writeTs(t.file, t.language, outContexts);
    const translated = outContexts.reduce((n, c) => n + c.messages.filter(m => m.translation && !m.vanished).length, 0);
    const all = outContexts.reduce((n, c) => n + c.messages.length, 0);
    console.log(`${path.basename(t.file)}: ${all} strings, ${translated} translated, ${all - translated} unfinished` +
      (vanished ? `, ${vanished} vanished` : ''));
  }
  console.log(`Scanned ${qmlFiles.length} QML files and ${cppFiles.length} C++ files, ${scanned.size} unique strings.`);
}

main();
