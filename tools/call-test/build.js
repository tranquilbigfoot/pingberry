// Builds phone.exe, which plays the phone on a PC, see run.js:
//   node tools/call-test/build.js <zig.exe> <folder of openssl-1.0.2u> <folder for the results>
// Needed are Zig (0.17) from ziglang.org and the source of OpenSSL 1.0.2u from openssl.org. OpenSSL is only built the first time, in about a minute.
const fs = require('fs'), path = require('path'), { execFile, execFileSync } = require('child_process');
const [zig, root, out] = process.argv.slice(2).map(p => path.resolve(p));
if (!out) { console.log('See the beginning of this file'); process.exit(1); }
const WINDOWS = ['-target', 'x86_64-windows-gnu'], library = path.join(out, 'libossl.a'), read = f => fs.readFileSync(f, 'utf8').replace(/\\\r?\n/g, ' ');
const values = (text, name) => ((new RegExp('^' + name + '\\s*=[ \\t]*(.*)$', 'm').exec(text) || [])[1] || '').trim().split(/\s+/).filter(Boolean);
fs.mkdirSync(path.join(out, 'obj'), { recursive: true });

async function buildOpenssl() {
    // It says "make: command not found" at the end, which doesn't matter
    try { execFileSync('perl', 'Configure mingw64 no-asm no-shared no-dso no-engine no-ssl2 no-ssl3 no-krb5 no-idea no-mdc2 no-rc5 no-gost no-cms no-jpake no-srp no-hw'.split(' '), { cwd: root, stdio: 'ignore' }); } catch {}
    const top = read(path.join(root, 'Makefile')), include = path.join(root, 'include/openssl'), jobs = [], objects = [];
    fs.mkdirSync(include, { recursive: true });
    fs.copyFileSync(path.join(root, 'e_os2.h'), path.join(include, 'e_os2.h'));
    fs.writeFileSync(path.join(root, 'crypto/buildinf.h'), '#define CFLAGS "test"\n#define PLATFORM "test"\n#define DATE "test"\n');
    for (const dir of ['crypto', ...values(top, 'SDIRS').map(d => 'crypto/' + d), 'ssl']) {
        const make = path.join(root, dir, 'Makefile');
        if (!fs.existsSync(make)) continue;
        const text = read(make);
        for (const h of values(text, 'EXHEADER')) if (fs.existsSync(path.join(root, dir, h))) fs.copyFileSync(path.join(root, dir, h), path.join(include, path.basename(h)));
        for (const c of values(text, 'LIBSRC')) if (/\.c$/.test(c) && fs.existsSync(path.join(root, dir, c))) jobs.push([dir, c]);
    }
    const flags = [...values(top, 'CFLAG').filter(f => f !== '-Wall' && f !== '-O3'), ...values(top, 'DEPFLAG'), '-O1', '-w', '-std=gnu89', '-DOPENSSL_NO_ASM',
        '-fno-strict-aliasing', '-fwrapv', '-fno-sanitize=undefined', // or it calculates wrongly on elliptic curves
        ...WINDOWS, ...['', 'include', 'crypto', 'crypto/modes', 'crypto/asn1', 'crypto/evp'].map(d => '-I' + path.join(root, d))];
    let bad = 0;
    const work = async () => {
        while (jobs.length) {
            const [dir, c] = jobs.shift(), o = path.join(out, 'obj', (dir + '_' + c).replace(/[\/.]/g, '_') + '.o');
            objects.push(o);
            await new Promise(done => execFile(zig, ['cc', '-c', ...flags, '-I' + path.join(root, dir), path.join(root, dir, c), '-o', o], (e, so, se) => { if (e && bad++ < 5) console.log(dir + '/' + c + ': ' + se.split('\n')[0]); done(); }));
        }
    };
    await Promise.all(Array.from({ length: 10 }, work));
    if (bad) throw new Error(bad + ' files of OpenSSL failed');
    fs.writeFileSync(path.join(out, 'list.txt'), objects.map(o => '"' + o.replace(/\\/g, '/') + '"').join('\n'));
    execFileSync(zig, ['ar', 'rcs', library, '@' + path.join(out, 'list.txt')]);
}

(async () => {
    if (!fs.existsSync(library)) await buildOpenssl();
    const src = path.join(__dirname, '../../src/CallLink.cpp'), exe = path.join(out, 'phone.exe');
    execFileSync(zig, ['c++', '-std=c++98', '-Wall', '-Wno-deprecated', '-Wno-variadic-macros', '-Wno-#warnings', ...WINDOWS, '-I' + path.join(root, 'include'),
        path.join(__dirname, 'phone.cpp'), src, library, '-lws2_32', '-lgdi32', '-lcrypt32', '-o', exe], { stdio: 'inherit' });
    console.log(exe);
})().catch(e => { console.log(e.message); process.exitCode = 1; });
