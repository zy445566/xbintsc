/**
 * End-to-end tests for the `fs/promises` gaps that used to be listed in
 * `doc/unimplemented/node/fs-promises.md`: positional descriptor semantics,
 * `AbortSignal` cancellation, asynchronous `Dir` methods, real watching, and the
 * asynchronous `FileHandle` streams.
 *
 * Output is canonical (`JSON.stringify` / explicit strings) so the differential
 * cases compare against Node byte for byte.
 */

import { join } from "node:path";
import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

const TIMEOUT = 120000;
const SETTLE = (ms: number): string => `await new Promise<void>((resolve) => setTimeout(resolve, ${ms}));`;

describeE2E("fs/promises gaps", (harness) => {
  const { runProgram, expectSameOutputAsNode } = harness;

  it("keeps the descriptor offset for positional reads and honours append mode", () => {
    const target = JSON.stringify(join(harness.workdir, `offsets_${Math.random().toString(36).slice(2)}.txt`));
    const output = runProgram(
      `
      import { promises as fsp } from "fs";
      async function main(): Promise<void> {
        const target = ${target};
        await fsp.writeFile(target, "0123456789");
        const handle = await fsp.open(target, "r");
        const head = Buffer.alloc(3);
        const read = await handle.read(head, 0, 3, 4);
        console.log("positional", read, head.toString());
        // Node documents that readFile starts at the current position; the
        // positional read above must not have moved that position.
        console.log("readFile", await handle.readFile("utf8"));
        await handle.close();

        const appender = await fsp.open(target, "a");
        await appender.appendFile("ZZ");
        await appender.close();
        console.log("append", await fsp.readFile(target, "utf8"));

        // Node's FileHandle.appendFile is writeFile at the current position;
        // only an 'a' handle (O_APPEND) writes at the end.
        await fsp.writeFile(target, "0123456789");
        const readWrite = await fsp.open(target, "r+");
        const one = Buffer.alloc(1);
        await readWrite.read(one, 0, 1, null);
        await readWrite.appendFile("Q");
        await readWrite.close();
        console.log("readWrite", await fsp.readFile(target, "utf8"));
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
    expect(output).toBe(
      "positional 3 456\nreadFile 0123456789\nappend 0123456789ZZ\nreadWrite 0Q23456789",
    );
  });

  it("rejects aborted operations with the signal's reason", () => {
    const target = JSON.stringify(join(harness.workdir, `abort_${Math.random().toString(36).slice(2)}.txt`));
    expectSameOutputAsNode(
      `
      import { promises as fsp } from "fs";
      function aborted(): AbortSignal {
        const controller = new AbortController();
        controller.abort();
        return controller.signal;
      }
      async function main(): Promise<void> {
        const target = ${target};
        await fsp.writeFile(target, "data");
        try {
          await fsp.readFile(target, { signal: aborted() });
        } catch (error) {
          console.log("already", (error as Error).name);
        }
        const controller = new AbortController();
        const pending = fsp.readFile(target, { signal: controller.signal });
        controller.abort();
        try {
          await pending;
        } catch (error) {
          console.log("pending", (error as Error).name);
        }
        const handle = await fsp.open(target, "r");
        const handleController = new AbortController();
        const handlePending = handle.readFile({ signal: handleController.signal });
        handleController.abort();
        try {
          await handlePending;
        } catch (error) {
          console.log("handle", (error as Error).name);
        }
        await handle.close();
        await fsp.unlink(target);
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
  });

  it("runs Dir callbacks asynchronously and returns promise reads", () => {
    const dir = JSON.stringify(join(harness.workdir, `dir_async_${Math.random().toString(36).slice(2)}`));
    expectSameOutputAsNode(
      `
      import { promises as fsp, opendirSync } from "fs";
      async function main(): Promise<void> {
        const base = ${dir};
        await fsp.mkdir(base, { recursive: true });
        await fsp.writeFile(base + "/a.txt", "a");
        await fsp.writeFile(base + "/b.txt", "b");

        const syncDir = opendirSync(base);
        let called = false;
        syncDir.read(() => { called = true; });
        console.log("callback deferred", called);
        ${SETTLE(20)}
        console.log("callback later", called);
        syncDir.closeSync();

        const promiseDir = await fsp.opendir(base);
        const first = await promiseDir.read();
        const second = await promiseDir.read();
        const end = await promiseDir.read();
        console.log("reads", first !== null, second !== null, end);
        await promiseDir.close();
        try {
          await promiseDir.read();
        } catch (error) {
          console.log("read closed", (error as any).code);
        }
        try {
          await promiseDir.close();
        } catch (error) {
          console.log("close twice", (error as any).code);
        }

        const loopDir = await fsp.opendir(base);
        const names: string[] = [];
        for await (const entry of loopDir) {
          if (entry !== null) names.push(entry.name);
        }
        console.log("iterator", names.sort().join(","));

        await fsp.rm(base, { recursive: true, force: true });
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
  });

  it("streams from a FileHandle asynchronously", () => {
    const base = JSON.stringify(join(harness.workdir, `fh_stream_${Math.random().toString(36).slice(2)}`));
    expectSameOutputAsNode(
      `
      import { promises as fsp } from "fs";
      async function main(): Promise<void> {
        const base = ${base};
        await fsp.mkdir(base, { recursive: true });
        const target = base + "/data.txt";
        await fsp.writeFile(target, "0123456789");

        // A FileHandle read stream starts at the handle's current position.
        const handle = await fsp.open(target, "r");
        const head = Buffer.alloc(2);
        await handle.read(head, 0, 2, null);
        const chunks: string[] = [];
        for await (const chunk of handle.createReadStream({ highWaterMark: 3 })) {
          chunks.push(String(chunk));
        }
        console.log("read", chunks.join("|"));
        try {
          await handle.stat();
          console.log("handle still open");
        } catch (error) {
          console.log("handle closed", (error as any).code);
        }

        const webHandle = await fsp.open(target, "r");
        const reader = webHandle.readableWebStream().getReader();
        const first = await reader.read();
        const decoder = new TextDecoder();
        console.log("web", first.done, decoder.decode(first.value as any));
        await reader.cancel();
        await webHandle.close().catch(() => {});

        const out = base + "/out.txt";
        const writer = await fsp.open(out, "w");
        const stream = writer.createWriteStream({ highWaterMark: 4 });
        let finished = "";
        stream.on("finish", () => { finished = "finish"; });
        console.log("write small", stream.write("ab"));
        console.log("write big", stream.write("cdefgh"));
        await new Promise<void>((resolve) => {
          stream.end("ij", () => resolve());
        });
        console.log("finished", finished, stream.bytesWritten);
        console.log("content", await fsp.readFile(out, "utf8"));

        const abortedHandle = await fsp.open(target, "r");
        const controller = new AbortController();
        const abortedStream = abortedHandle.createReadStream({ signal: controller.signal });
        const abortError = new Promise<string>((resolve) => {
          abortedStream.on("error", (error: Error) => resolve(error.name));
        });
        controller.abort();
        console.log("stream abort", await abortError);

        const preAborted = new AbortController();
        preAborted.abort();
        const preHandle = await fsp.open(target, "r");
        const preStream = preHandle.createReadStream({ signal: preAborted.signal });
        const preError = new Promise<string>((resolve) => {
          preStream.on("error", (error: Error) => resolve(error.name));
        });
        console.log("pre-aborted", await preError);

        await fsp.rm(base, { recursive: true, force: true });
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
  });

  it("watches a directory and a file with real events", () => {
    const base = JSON.stringify(join(harness.workdir, `watch_${Math.random().toString(36).slice(2)}`));
    const output = runProgram(
      `
      import { watch, promises as fsp } from "fs";
      async function main(): Promise<void> {
        const base = ${base};
        await fsp.mkdir(base, { recursive: true });
        const events: string[] = [];
        const watcher = watch(base, (eventType: string, filename: any) => {
          events.push(eventType + ":" + String(filename));
        });
        ${SETTLE(150)}
        await fsp.writeFile(base + "/a.txt", "hello");
        ${SETTLE(300)}
        await fsp.writeFile(base + "/a.txt", "hello world");
        ${SETTLE(300)}
        await fsp.unlink(base + "/a.txt");
        ${SETTLE(300)}
        watcher.close();
        console.log("dir", Array.from(new Set(events)).sort().join(","));

        try {
          watch(base + "/absent");
          console.log("missing did not throw");
        } catch (error) {
          console.log("missing", (error as any).code);
        }

        const fileEvents: string[] = [];
        await fsp.writeFile(base + "/file.txt", "one");
        const fileWatcher = watch(base + "/file.txt", (eventType: string, filename: any) => {
          fileEvents.push(eventType + ":" + String(filename));
        });
        ${SETTLE(150)}
        await fsp.writeFile(base + "/file.txt", "two-longer");
        ${SETTLE(300)}
        await fsp.unlink(base + "/file.txt");
        ${SETTLE(300)}
        fileWatcher.close();
        console.log("file", Array.from(new Set(fileEvents)).sort().join(","));

        const abortController = new AbortController();
        const abortEvents: string[] = [];
        const abortWatcher = watch(base, { signal: abortController.signal });
        abortWatcher.on("close", () => { abortEvents.push("close"); });
        abortController.abort();
        ${SETTLE(20)}
        console.log("watch abort", abortEvents.join(","));

        await fsp.rm(base, { recursive: true, force: true });
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
    expect(output).toBe(
      "dir change:a.txt,rename:a.txt\nmissing ENOENT\nfile change:file.txt,rename:file.txt\nwatch abort close",
    );
  });

  it("exposes fs.promises.watch as an async iterator", () => {
    const base = JSON.stringify(join(harness.workdir, `watch_iter_${Math.random().toString(36).slice(2)}`));
    const output = runProgram(
      `
      import { promises as fsp, mkdirSync, writeFileSync, rmSync } from "fs";
      function sleep(ms: number): Promise<void> {
        return new Promise<void>((resolve) => setTimeout(resolve, ms));
      }
      async function main(): Promise<void> {
        const base = ${base};
        mkdirSync(base, { recursive: true });

        const iterator = fsp.watch(base);
        console.log("shape", typeof iterator.next, typeof iterator[Symbol.asyncIterator]);
        const pending = iterator.next();
        await sleep(150);
        writeFileSync(base + "/created.txt", "x");
        const event = await pending;
        console.log("event", event.done, event.value.eventType, event.value.filename);
        await iterator.return();

        mkdirSync(base + "/sub", { recursive: true });
        const recursive = fsp.watch(base, { recursive: true });
        const nested = recursive.next();
        await sleep(150);
        writeFileSync(base + "/sub/nested.txt", "y");
        let nestedEvent = await nested;
        // The directory's own mtime also changes; wait for the nested entry.
        while ((nestedEvent.value as any).filename.indexOf("/") < 0) {
          nestedEvent = await recursive.next();
        }
        console.log("nested", (nestedEvent.value as any).filename);
        await recursive.return();

        const absent = fsp.watch(base + "/absent");
        try {
          await absent.next();
          console.log("absent did not reject");
        } catch (error) {
          console.log("absent", (error as any).code);
        }

        const controller = new AbortController();
        const aborting = fsp.watch(base, { signal: controller.signal });
        const abortPending = aborting.next();
        controller.abort();
        try {
          await abortPending;
          console.log("abort did not reject");
        } catch (error) {
          console.log("abort", (error as Error).name);
        }

        rmSync(base, { recursive: true, force: true });
      }
      main();
      `,
      { extensions: true, timeout: TIMEOUT },
    );
    expect(output).toBe(
      "shape function function\nevent false rename created.txt\nnested sub/nested.txt\nabsent ENOENT\nabort AbortError",
    );
  });
});
