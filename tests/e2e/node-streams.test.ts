/**
 * End-to-end tests for `fs.createReadStream` / `fs.createWriteStream` and
 * `FileHandle.createReadStream`: the stream-shaped file APIs the coding agent
 * uses to read files chunk by chunk and to persist long command output.
 */

import { readFileSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (fs streams)", (harness) => {
  const { runProgram } = harness;

  it("streams files through createReadStream and createWriteStream", () => {
    const sourcePath = join(harness.workdir, `stream-src-${Math.random().toString(36).slice(2)}.txt`);
    const destPath = join(harness.workdir, `stream-dest-${Math.random().toString(36).slice(2)}.txt`);
    writeFileSync(sourcePath, "one\ntwo\nthree\n");
    const source = `
      import { createReadStream, createWriteStream } from "node:fs";
      import { open } from "node:fs/promises";
      const sourcePath = ${JSON.stringify(sourcePath)};
      const destPath = ${JSON.stringify(destPath)};

      // The read tool delegates through \`yield*\` inside an async generator.
      async function* handleChunks(): AsyncIterable<Uint8Array> {
        const handle = await open(sourcePath, "r");
        try {
          yield* handle.createReadStream({ end: 2, autoClose: false });
        } finally {
          await handle.close();
        }
      }
      let prefix = "";
      for await (const chunk of handleChunks()) prefix += chunk.toString();
      console.log("handle", prefix);

      let events = "";
      await new Promise<void>((resolve) => {
        const readStream = createReadStream(sourcePath, { encoding: "utf8" });
        readStream.on("data", (chunk: string) => { events += chunk; });
        readStream.on("close", resolve);
      });
      console.log("events", events.trim().split("\\n").join(","));

      const writeStream = createWriteStream(destPath, { flags: "w" });
      let opened = false;
      writeStream.once("open", () => { opened = true; });
      writeStream.on("error", (error: Error) => console.log("error", error.message));
      const closed = new Promise<void>((resolve) => writeStream.once("close", resolve));
      writeStream.write("full-");
      writeStream.write(events.length > 0 ? "output" : "missing");
      writeStream.end();
      await closed;
      console.log("wrote", opened);
    `;
    expect(runProgram(source, { extensions: true })).toBe("handle one\nevents one,two,three\nwrote true");
    expect(readFileSync(destPath, "utf8")).toBe("full-output");
  });
});
