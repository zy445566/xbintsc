/**
 * End-to-end tests for the Node `child_process` / `process` details a coding
 * agent relies on: a real `child.pid`, `process.kill` (including negative pids
 * for a detached process group), `detached`, and byte-accurate stdout chunks.
 *
 * The child is this same binary in a "child" mode instead of `/bin/sh`: a
 * shell path does not exist on every host, and a shell that starts a grandchild
 * keeps the capture pipes open after the shell itself is killed, so `close`
 * would wait for that grandchild. Spawning `process.execPath` exercises the
 * same spawn/kill/capture path on every platform.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (process control)", (harness) => {
  const { runProgram } = harness;

  it("exposes the child pid and kills a detached child", () => {
    const source = `
      import { spawn } from "node:child_process";

      if (process.argv[2] === "child") {
        setTimeout(() => {}, 30000);
      } else {
        const child = spawn(process.execPath, ["child"], {
          detached: true,
          stdio: ["ignore", "pipe", "pipe"],
        });
        console.log("pid", typeof child.pid === "number", child.pid > 0);
        /* A detached POSIX child leads its own process group, so a negative pid
         * reaches it through the group; Windows has no process groups and takes
         * the positive pid. */
        const target = process.platform === "win32" ? child.pid : -child.pid;
        const started = Date.now();
        setTimeout(() => {
          try {
            process.kill(target, "SIGKILL");
          } catch (error) {
            console.log("kill-error");
          }
        }, 100);
        child.once("close", () => {
          console.log("fast", Date.now() - started < 5000);
          /* The child is gone by the time "close" fires, so the second kill must
           * reject with ESRCH — also on Windows, where a dead pid used to look
           * like a permission error. */
          try {
            process.kill(target, "SIGKILL");
            console.log("gone", "still-running");
          } catch (error) {
            console.log("gone", error.code);
          }
        });
      }
    `;
    expect(runProgram(source, { extensions: true, timeout: 15000 })).toBe(
      "pid true true\nfast true\ngone ESRCH",
    );
  });

  it("kills a child through ChildProcess.kill", () => {
    const source = `
      import { spawn } from "node:child_process";

      if (process.argv[2] === "child") {
        setTimeout(() => {}, 30000);
      } else {
        const child = spawn(process.execPath, ["child"]);
        const started = Date.now();
        /* The first call reaches the live child. The second one runs after
         * "close", when there is nothing left to signal, and answers false —
         * Node's reply for a destroyed handle — instead of throwing. */
        console.log("sent", child.kill("SIGKILL"));
        child.once("close", () => console.log("killed", Date.now() - started < 5000, child.kill()));
      }
    `;
    expect(runProgram(source, { extensions: true, timeout: 15000 })).toBe(
      "sent true\nkilled true false",
    );
  });

  it("delivers stdout chunks as byte-accurate Buffers", () => {
    const source = `
      import { spawn } from "node:child_process";

      if (process.argv[2] === "child") {
        process.stdout.write("hello world\\n");
      } else {
        const child = spawn(process.execPath, ["child"]);
        child.stdout.on("data", (chunk: Buffer) => {
          console.log("chunk", chunk.length, JSON.stringify(new TextDecoder().decode(chunk)));
        });
      }
    `;
    expect(runProgram(source, { extensions: true })).toBe('chunk 12 "hello world\\n"');
  });
});
