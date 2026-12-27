// Runs JavaScript inside main.qml, in the app on the BB10 simulator:
//   node tools/sim.js "welcomeSheet.close()" "pinPage.signUp"
// Each argument is one expression; "wait 2000" waits, and "shot picture.png" saves what the
// app shows, in the size of the phone. Only builds for the simulator listen,
// see src/Driver.hpp. SIM is the simulator's address.
const net = require("net"), fs = require("fs"), zlib = require("zlib");
const steps = process.argv.slice(2), socket = net.connect(5599, process.env.SIM || "192.168.80.129");
let text = "", picture = "";

// "shot width height pixels" -> a PNG
function save(answer) {
    const [, width, height, data] = answer.split(" "), w = +width, h = +height;
    const pixels = zlib.inflateSync(Buffer.from(data, "base64").subarray(4)); // Qt puts the length first
    const lines = Buffer.alloc((w * 3 + 1) * h);
    for (let y = 0; y < h; y++) pixels.copy(lines, y * (w * 3 + 1) + 1, y * w * 3, (y + 1) * w * 3);
    const chunk = (type, body) => {
        const b = Buffer.alloc(12 + body.length);
        b.writeUInt32BE(body.length, 0); b.write(type, 4, "latin1"); body.copy(b, 8);
        b.writeUInt32BE(zlib.crc32(b.subarray(4, 8 + body.length)), 8 + body.length);
        return b;
    };
    const head = Buffer.alloc(13);
    head.writeUInt32BE(w, 0); head.writeUInt32BE(h, 4); head[8] = 8; head[9] = 2;
    fs.writeFileSync(picture, Buffer.concat([Buffer.from("89504e470d0a1a0a", "hex"), chunk("IHDR", head),
        chunk("IDAT", zlib.deflateSync(lines, { level: 9 })), chunk("IEND", Buffer.alloc(0))]));
}

function next() {
    if (!steps.length) return socket.end();
    const step = steps.shift(), wait = /^wait (\d+)$/.exec(step);
    if (wait) return setTimeout(next, +wait[1]);
    const shot = /^shot (.+)$/.exec(step);
    if (shot) picture = shot[1];
    if (shot) return socket.write("shot\n");
    socket.write(step.replace(/\n/g, " ") + "\n");
}
socket.on("connect", next);
socket.on("data", data => {
    text += data.toString("utf8");
    let end;
    while ((end = text.indexOf("\n")) >= 0) {
        const answer = text.slice(0, end);
        if (answer.startsWith("shot ")) save(answer);
        else if (end) console.log(answer);
        text = text.slice(end + 1);
        next();
    }
});
socket.on("error", e => { console.log("The app in the simulator does not answer: " + e.message); process.exit(1); });
