// Takes encrypted connections for the LiveKit server, as a web server in front of it does
import { readFileSync } from "node:fs";
import net from "node:net";
import tls from "node:tls";
tls.createServer({ key: readFileSync("/tls/key.pem"), cert: readFileSync("/tls/cert.pem") }, from => {
    const to = net.connect(7880, "sfu");
    from.pipe(to).pipe(from);
    from.on("error", () => to.destroy()); to.on("error", () => from.destroy());
    from.on("close", () => to.destroy());
}).listen(7443);
