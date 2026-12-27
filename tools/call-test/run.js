// Lets phone.cpp call page.html in Edge, on this PC: node run.js <phone.exe> [seconds] [tone|back] [called|relay [called]]
// called: the page calls instead. tone: the page sends a tone. back: phone.cpp does, and the page sends it back.
// With CALL_VIDEO=<file.h264>, phone.cpp also sends that as the picture of its camera, and offers
// video when it calls. CALL_ANSWER=none lets the page refuse the video, watch: only take it.
// NET_LOSS, NET_KBIT, NET_FROM and NET_TO make the relay a bad network, see turn-server.js.
// relay: a local TURN server is started and both sides must use it (iceTransportPolicy 'relay').
if (process.env.CALL_VIDEO) process.env.CALL_VIDEO = require('path').resolve(process.env.CALL_VIDEO);
const http = require('http'), fs = require('fs'), path = require('path'), os = require('os'), { spawn } = require('child_process');
const mode = process.argv[5] || '', relay = mode === 'relay';
const called = relay ? process.argv[6] === 'called' : mode === 'called';
const phone = path.resolve(process.argv[2]), dir = fs.mkdtempSync(path.join(os.tmpdir(), 'call-test-'));
const EDGE = 'C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe';
const TURN_PORT = +process.env.TURN_PORT || 13478, TURN_USER = 'pingberry', TURN_PASSWORD = 'relay-test-password', TURN_REALM = 'pingberry.test';
let browser, turn;

if (relay) {
    turn = spawn(process.execPath, [path.join(__dirname, 'turn-server.js'), String(TURN_PORT), TURN_USER, TURN_PASSWORD, TURN_REALM], { stdio: 'inherit' });
    turn.on('exit', () => { console.log('turn: server stopped'); });
}

const server = http.createServer(async (q, r) => {
    let body = ''; for await (const part of q) body += part;
    if (/^\/(offer|answer)$/.test(q.url)) {
        const file = path.join(dir, q.url.slice(1) + '.sdp');
        if (q.method === 'GET') return r.end(fs.existsSync(file) ? fs.readFileSync(file) : '');
        fs.writeFileSync(file + '.tmp', body); fs.renameSync(file + '.tmp', file); return r.end();
    }
    if (q.url === '/log') { console.log('page:  ' + body); return r.end(); }
    r.setHeader('Content-Type', 'text/html'); r.end(fs.readFileSync(path.join(__dirname, 'page.html')));
}).listen(0, '127.0.0.1', () => {
    const phoneArgs = ['127.0.0.1:' + TURN_PORT, process.argv[3] || '10', process.argv[4] || 'tone', path.join(os.tmpdir(), 'call-test-tone.bin')];
    if (called) phoneArgs.push('called');
    if (relay) phoneArgs.push('relay', '127.0.0.1:' + TURN_PORT, TURN_USER, TURN_PASSWORD);
    const p = spawn(phone, phoneArgs, { cwd: dir, stdio: 'inherit' });
    const wait = setInterval(() => {
        if (!called && !fs.existsSync(path.join(dir, 'offer.sdp'))) return;
        clearInterval(wait);
        let url = 'http://127.0.0.1:' + server.address().port + '/?local=' + (process.argv[4] || 'tone') + (called ? '&calls' : '') +
            (process.env.CALL_ANSWER ? '&video=' + process.env.CALL_ANSWER : '');
        if (relay) {
            url += '&stun=' + encodeURIComponent('stun:127.0.0.1:' + TURN_PORT);
            url += '&turn=' + encodeURIComponent('turn:127.0.0.1:' + TURN_PORT + '?transport=udp');
            url += '&turnUser=' + encodeURIComponent(TURN_USER);
            url += '&turnPassword=' + encodeURIComponent(TURN_PASSWORD);
            url += '&relay';
        }
        browser = spawn(EDGE, ['--headless=new', '--no-first-run', '--autoplay-policy=no-user-gesture-required', '--user-data-dir=' + path.join(dir, 'edge'), url], { stdio: 'ignore' });
    }, 50);
    p.on('exit', code => setTimeout(() => {
        if (browser) browser.kill();
        if (turn) turn.kill();
        server.close(); server.closeAllConnections(); process.exitCode = code; clearInterval(wait);
        setTimeout(() => { try {
            // Keep what the phone received and said, before the temp folder goes
            for (const f of ['video.h264', 'offer.sdp', 'answer.sdp']) {
                const from = path.join(dir, f);
                if (fs.existsSync(from)) fs.copyFileSync(from, path.join(process.cwd(), 'last-' + f));
            }
        } catch {} try { fs.rmSync(dir, { recursive: true, force: true }); } catch {} process.exit(code); }, 1500);
    }, 1500));
});
