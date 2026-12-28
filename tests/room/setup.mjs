// Accounts and encrypted chats on the test server: prints the two chats' IDs
const HS = "http://192.168.80.1:8009/_matrix/client/v3/", tokens = {};
async function ask(method, path, body, user) {
    const reply = await fetch(HS + path, { method, body: JSON.stringify(body), headers: { "Content-Type": "application/json", ...(user && { Authorization: "Bearer " + tokens[user] }) } });
    const answer = await reply.json(); if (!reply.ok) throw new Error(path + ": " + JSON.stringify(answer)); return answer;
}
for (const username of ["pingberry", "crash", "alice", "bob"])
    tokens[username] = (await ask("POST", "register", { username, password: "password", device_id: "SETUP" + username, auth: { type: "m.login.dummy" } })).access_token;
// alice made them, so that the caller may not notify the whole room, as in many chats
for (const [name, people] of [["pingberry", ["pingberry", "bob"]], ["crash", ["crash"]]]) {
    const { room_id } = await ask("POST", "createRoom", { preset: "private_chat", name, invite: people.map(p => `@${p}:hs`),
        power_level_content_override: { events: { "org.matrix.msc3401.call.member": 0 } },
        initial_state: [{ type: "m.room.encryption", state_key: "", content: { algorithm: "m.megolm.v1.aes-sha2" } }] }, "alice");
    for (const p of people) await ask("POST", "join/" + encodeURIComponent(room_id), {}, p);
    console.log(room_id);
}
for (const user in tokens) await ask("POST", "logout", {}, user);
