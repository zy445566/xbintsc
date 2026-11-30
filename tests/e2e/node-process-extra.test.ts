/**
 * End-to-end tests for the Node `child_process` / `process` details a coding
 * agent relies on: a real `child.pid`, `process.kill` (including negative pids
 * for a detached process group), `detached`, and byte-accurate stdout chunks.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (process control)", (harness) => {
  const { runProgram } = harness;

  it("exposes the child pid and kills a detached process group", () => {
    const source = `
      import { spawn } from "node:child_process";
      const child = spawn("/bin/sh", ["-c", "sleep 30"], {
        detached: true,
        stdio: ["ignore", "pipe", "pipe"],
      });
      console.log("pid", typeof child.pid === "number", child.pid > 0);
      const started = Date.now();
      setTimeout(() => {
        try {
          process.kill(-child.pid, "SIGKILL");
        } catch (error) {
          console.log("kill-error");
        }
      }, 100);
      child.once("close", () => console.log("fast", Date.now() - started < 5000));
    `;
    expect(runProgram(source, { extensions: true, timeout: 15000 })).toBe("pid true true\nfast true");
  });

  it("delivers stdout chunks as byte-accurate Buffers", () => {
    const source = `
      import { spawn } from "node:child_process";
      const child = spawn("/bin/sh", ["-c", "printf 'hello world\\n'"]);
      child.stdout.on("data", (chunk: Buffer) => {
        console.log("chunk", chunk.length, JSON.stringify(new TextDecoder().decode(chunk)));
      });
    `;
    expect(runProgram(source, { extensions: true })).toBe('chunk 12 "hello world\\n"');
  });
});
