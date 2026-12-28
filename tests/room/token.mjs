import { AccessToken } from "livekit-server-sdk";
const token = new AccessToken("devkey", "secret", { identity: process.argv[2], ttl: 600 });
token.addGrant({ room: "test", roomJoin: true, canPublish: true, canSubscribe: true });
console.log(await token.toJwt());
