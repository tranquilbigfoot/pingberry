// Draws the faces and the photo for tools/demo-server.js with Edge:  node tools/demo/make-pictures.js
// None of these people exist.
const cp = require("child_process"), fs = require("fs"), os = require("os"), path = require("path");
const EDGE = "C:/Program Files (x86)/Microsoft/Edge/Application/msedge.exe";
const face = (back, skin, hair, top, style) => `<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 128 128">
  <rect width="128" height="128" fill="${back}"/>${style === "long" ? `<path d="M30 60C28 22 100 22 98 60L102 104H26Z" fill="${hair}"/>` : ""}${style === "puff" ? `<circle cx="64" cy="46" r="36" fill="${hair}"/>` : ""}
  <path d="M18 128C18 100 42 94 64 94S110 100 110 128Z" fill="${top}"/><path d="M54 78H74V98C74 104 54 104 54 98Z" fill="${skin}"/><path d="M54 84C60 92 68 92 74 84V90C68 96 60 96 54 90Z" fill="#000" opacity=".12"/>
  <ellipse cx="64" cy="60" rx="22" ry="26" fill="${skin}"/>${{ short: `<path d="M41 58C38 26 90 26 87 58C84 44 74 42 64 43S44 44 41 58Z" fill="${hair}"/>`,
    long: `<path d="M41 62C38 28 90 28 87 62C82 46 72 42 58 42C50 46 44 52 41 62Z" fill="${hair}"/>`, puff: `<path d="M42 54C44 36 84 36 86 54C78 44 50 44 42 54Z" fill="${hair}"/>`,
    beard: `<path d="M41 56C38 28 90 28 87 56C84 44 74 42 64 43S44 44 41 56Z" fill="${hair}"/><path d="M42 62C44 96 84 96 86 62C82 74 76 74 64 74S46 74 42 62Z" fill="${hair}"/>`,
    cap: `<path d="M40 52C40 26 88 26 88 52Z" fill="${hair}"/><rect x="38" y="49" width="62" height="6" rx="3" fill="${hair}"/>` }[style]}
  <circle cx="56" cy="60" r="2.600" fill="#2A1A1A"/><circle cx="72" cy="60" r="2.600" fill="#2A1A1A"/><path d="M57 72Q64 78 71 72" fill="none" stroke="${style === "beard" ? "#FFFFFF" : "#7A3B34"}" stroke-width="2.600" stroke-linecap="round"/></svg>`;
const room = (back, art) => `<svg xmlns="http://www.w3.org/2000/svg" width="256" height="256" viewBox="0 0 128 128"><rect width="128" height="128" fill="${back}"/>${art}</svg>`;
let keys = ""; for (let y = 0; y < 3; y++) for (let x = 0; x < 5; x++) keys += `<rect x="${23 + x * 17}" y="${40 + y * 18}" width="14" height="14" rx="3" fill="#FFF"/>`;
const pictures = {
    maya: face("#F2B84B", "#8A5A3C", "#2B1B17", "#1F6F78", "puff"), jonas: face("#7FB7D9", "#F0C9A8", "#B9772E", "#34495E", "beard"),
    priya: face("#E58FA7", "#B97A55", "#1E1416", "#5B2A86", "long"), theo: face("#8FC49A", "#E2B08C", "#C0392B", "#2C3E50", "cap"),
    lena: face("#C3A6E0", "#F3D2BC", "#D9A441", "#A23E48", "long"), sam: face("#5E6B7D", "#D9A47E", "#2F2A28", "#E0E4EA", "short"),
    club: room("#54246B", keys), hike: room("#3F8F6B", `<path d="M8 100L46 44L66 74L82 54L120 100Z" fill="#FFF"/><circle cx="94" cy="36" r="10" fill="#FFE08A"/>`),
    books: room("#C2603A", `<path d="M22 40Q44 32 64 42Q84 32 106 40V94Q84 86 64 96Q44 86 22 94Z" fill="#FFF"/><path d="M64 42V96" stroke="#C2603A" stroke-width="4"/>`),
    photo: `<svg xmlns="http://www.w3.org/2000/svg" width="1200" height="800" viewBox="0 0 1200 800"><defs><linearGradient id="s" x1="0" y1="0" x2="0" y2="1"><stop offset="0" stop-color="#3B2A6B"/><stop offset=".55" stop-color="#E8795A"/><stop offset="1" stop-color="#FFD28A"/></linearGradient></defs><rect width="1200" height="800" fill="url(#s)"/><circle cx="820" cy="430" r="70" fill="#FFF1C9"/><path d="M0 520L240 300L420 470L600 280L860 520L1010 400L1200 540V800H0Z" fill="#5C3A6E"/><path d="M0 620L300 470L560 610L820 500L1200 640V800H0Z" fill="#3A2350"/><path d="M0 720Q300 640 640 710T1200 700V800H0Z" fill="#1F1430"/><g fill="#120B1E"><path d="M180 720L215 560L250 720Z"/><path d="M255 735L285 600L315 735Z"/><path d="M930 730L970 550L1010 730Z"/></g></svg>`
};
const folder = fs.mkdtempSync(path.join(os.tmpdir(), "demo-"));
for (const name in pictures) {
    const [, w, h] = /width="(\d+)" height="(\d+)"/.exec(pictures[name]), page = path.join(folder, name + ".html");
    fs.writeFileSync(page, "<style>*{margin:0}svg{display:block}</style>" + pictures[name]);
    cp.execFileSync(EDGE, ["--headless", "--disable-gpu", "--no-first-run", "--hide-scrollbars", "--force-device-scale-factor=1", `--window-size=${w},${h}`,
        "--user-data-dir=" + path.join(folder, "profile"), "--screenshot=" + path.join(__dirname, name + ".png"), "file:///" + page.replace(/\\/g, "/")], { stdio: "ignore", timeout: 30000 });
}
