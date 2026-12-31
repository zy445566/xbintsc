import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

/**
 * `select(2)` has a platform `FD_SETSIZE` limit (64 sockets on Windows).
 * Exceeding it used to make later watchers disappear from the set without an
 * error, so a server simply stopped accepting connections. The reactor now uses
 * `poll`/`WSAPoll`, where the request size is not capped by `fd_set`.
 */
describeE2E("event loop descriptor limits", (harness) => {
  it.runIf(process.platform === "win32")("serves more than FD_SETSIZE watched sockets", () => {
    const source = `
      import net from "node:net";

      function listen(server: any): Promise<number> {
        return new Promise<number>((resolve, reject) => {
          server.on("error", reject);
          server.listen(0, "127.0.0.1", () => resolve(server.address().port));
        });
      }

      async function main(): Promise<void> {
        const servers: any[] = [];
        for (let i = 0; i < 80; i++) {
          const filler = net.createServer();
          servers.push(filler);
          await listen(filler);
        }
        const echo = net.createServer((socket: any) => {
          socket.on("data", (data: any) => {
            socket.write("echo:" + data);
            socket.end();
          });
        });
        servers.push(echo);
        const port = await listen(echo);
        const client = net.connect(port, "127.0.0.1");
        client.write("ping");
        const data = await new Promise<any>((resolve) => client.on("data", resolve));
        await new Promise<void>((resolve) => client.on("end", resolve));
        for (const server of servers) server.close();
        console.log("servers", servers.length, "reply", data);
      }
      main();
    `;
    expect(harness.runProgram(source, { extensions: true, timeout: 30000 })).toBe("servers 81 reply echo:ping");
  });
});
