// Makes the pictures of the welcome pages, with Edge. Run it from the project folder:
//   node branding/make-welcome.js
const cp = require("child_process"), fs = require("fs"), os = require("os"), path = require("path");
const EDGE = "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe", SIZE = 240;

const white = 'fill="none" stroke="#FFFFFF" stroke-width="7" stroke-linecap="round" stroke-linejoin="round"';
const pictures = {
    // A person in front of a net of servers
    account: `<g stroke="#C9A6DB" stroke-width="4"><path d="M60 60L26 36M60 60L94 36M60 60L22 78M60 60L98 78"/></g>
        <g fill="#C9A6DB"><circle cx="26" cy="36" r="7"/><circle cx="94" cy="36" r="7"/><circle cx="22" cy="78" r="7"/><circle cx="98" cy="78" r="7"/></g>
        <circle cx="60" cy="47" r="14" fill="#FFFFFF"/><path d="M34 91C34 75 45 67 60 67S86 75 86 91Z" fill="#FFFFFF"/>`,
    lock: `<path d="M43 56V44A17 17 0 0 1 77 44V56" ${white}/><rect x="33" y="54" width="54" height="40" rx="8" fill="#FFFFFF"/>
        <circle cx="60" cy="70" r="5.500" fill="#54246B"/><path d="M60 72V82" stroke="#54246B" stroke-width="5" stroke-linecap="round"/>`,
    // A card and a bubble, in different colors
    looks: `<rect x="24" y="32" width="58" height="26" rx="4" fill="#FFFFFF"/><circle cx="36" cy="45" r="6" fill="#9A52BE"/>
        <path d="M48 41H74M48 49H66" stroke="#C9A6DB" stroke-width="4" stroke-linecap="round"/>
        <path d="M50 66H86A10 10 0 0 1 96 76V80A10 10 0 0 1 86 90H50A10 10 0 0 1 40 80V76A10 10 0 0 1 50 66Z" fill="#C9A6DB"/>
        <g fill="#54246B"><circle cx="56" cy="78" r="4"/><circle cx="68" cy="78" r="4"/><circle cx="80" cy="78" r="4"/></g>`,
    video: `<rect x="24" y="40" width="50" height="42" rx="8" fill="#FFFFFF"/><path d="M79 56L97 44V78L79 66Z" fill="#C9A6DB"/>`,
    // The app made small, still on
    minimise: `<rect x="32" y="22" width="56" height="78" rx="8" ${white}/><rect x="43" y="34" width="34" height="24" rx="4" fill="#C9A6DB"/>
        <path d="M60 88V69M52 76L60 68L68 76" ${white}/>`
};

const folder = fs.mkdtempSync(path.join(os.tmpdir(), "welcome-"));
for (const name in pictures) {
    const page = path.join(folder, name + ".html"), out = path.resolve("assets/images/welcome-" + name + ".png");
    fs.writeFileSync(page, `<style>*{margin:0}svg{display:block}</style><svg xmlns="http://www.w3.org/2000/svg" width="${SIZE}" height="${SIZE}" viewBox="0 0 120 120">
        <defs><linearGradient id="a" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#9A52BE"/><stop offset="1" stop-color="#54246B"/></linearGradient></defs>
        <circle cx="60" cy="60" r="59" fill="url(#a)"/>${pictures[name]}</svg>`);
    fs.rmSync(out, { force: true });
    cp.execFileSync(EDGE, ["--headless", "--disable-gpu", "--no-first-run", "--hide-scrollbars",
        "--force-device-scale-factor=1", "--default-background-color=00000000", "--window-size=" + SIZE + "," + SIZE,
        "--user-data-dir=" + path.join(folder, "profile"), "--screenshot=" + out, "file:///" + page.replace(/\\/g, "/")],
        { stdio: "ignore", timeout: 60000 });
    if (!fs.existsSync(out)) throw new Error("Edge made no picture: " + name);
}
try { fs.rmSync(folder, { recursive: true, force: true, maxRetries: 5 }); } catch (e) {} // Edge may still use it
