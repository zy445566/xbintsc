/**
 * End-to-end tests for `node:zlib` and `node:stream/promises`.
 *
 * The programs exercise the miniz-backed codec (gzip, zlib and raw DEFLATE,
 * both directions), the pipeline's zlib transform stages and its in-memory
 * stream support, and decompression of fixtures produced by Node itself.
 */

import { readFileSync, writeFileSync } from "node:fs";
import { deflateRawSync, deflateSync, gzipSync, gunzipSync } from "node:zlib";
import { join } from "node:path";
import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E("end-to-end compilation (zlib and stream/promises)", (harness) => {
  const { runProgram } = harness;

  it("compresses and decompresses files with stream/promises", () => {
    const sourcePath = join(harness.workdir, `pipe-src-${Math.random().toString(36).slice(2)}.txt`);
    const gzPath = join(harness.workdir, `pipe-mid-${Math.random().toString(36).slice(2)}.gz`);
    const destPath = join(harness.workdir, `pipe-dest-${Math.random().toString(36).slice(2)}.txt`);
    const payload = "hello gzip ".repeat(200);
    writeFileSync(sourcePath, payload);
    const source = `
      import { createReadStream, createWriteStream, statSync } from "node:fs";
      import { pipeline } from "node:stream/promises";
      import { createGzip, createGunzip } from "node:zlib";
      await pipeline(
        createReadStream(${JSON.stringify(sourcePath)}),
        createGzip(),
        createWriteStream(${JSON.stringify(gzPath)}),
      );
      console.log(statSync(${JSON.stringify(gzPath)}).size < statSync(${JSON.stringify(sourcePath)}).size);
      await pipeline(
        createReadStream(${JSON.stringify(gzPath)}),
        createGunzip(),
        createWriteStream(${JSON.stringify(destPath)}),
      );
      console.log(statSync(${JSON.stringify(destPath)}).size === statSync(${JSON.stringify(sourcePath)}).size);
    `;
    expect(runProgram(source, { extensions: true })).toBe("true\ntrue");
    expect(gunzipSync(readFileSync(gzPath)).toString("utf8")).toBe(payload);
    expect(readFileSync(destPath, "utf8")).toBe(payload);
  });

  it("runs pipeline over in-memory streams and rejects invalid destinations", () => {
    const source = `
      import { Readable, Writable, Transform } from "node:stream";
      import { pipeline, finished } from "node:stream/promises";
      const collected: string[] = [];
      const sink = new Writable({
        write(chunk: unknown, _encoding: unknown, callback: () => void) {
          collected.push(String(chunk));
          callback();
        },
      });
      const upper = new Transform({
        transform(chunk: unknown, _encoding: unknown, callback: (error: unknown, data: unknown) => void) {
          callback(null, String(chunk).toUpperCase());
        },
      });
      await pipeline(Readable.from(["ab", "cd"]), upper, sink);
      console.log(collected.join(""));
      await finished(Readable.from(["done"]));
      console.log("finished");
      try {
        await pipeline(Readable.from(["x"]), null);
        console.log("no error");
      } catch (error: any) {
        console.log(error instanceof TypeError);
      }
    `;
    expect(runProgram(source, { extensions: true })).toBe("ABCD\nfinished\ntrue");
  });

  it("round-trips empty payloads through every wrapper", () => {
    const source = `
      import { gzipSync, gunzipSync, deflateSync, inflateSync, deflateRawSync, inflateRawSync } from "node:zlib";
      console.log(gunzipSync(gzipSync("")).length, inflateSync(deflateSync("")).length, inflateRawSync(deflateRawSync("")).length);
    `;
    expect(runProgram(source, { extensions: true })).toBe("0 0 0");
  });

  it("applies createDeflate and createDeflateRaw (and their inflate counterparts)", () => {
    const source = `
      import { createDeflate, createDeflateRaw, createInflate, createInflateRaw } from "node:zlib";
      import { Readable, Writable } from "node:stream";
      import { pipeline } from "node:stream/promises";
      const text = "raw deflate transform ".repeat(40);

      function collect() {
        const chunks: unknown[] = [];
        const sink = new Writable({
          write(chunk: unknown, _encoding: unknown, callback: () => void) {
            chunks.push(chunk);
            callback();
          },
        });
        return { sink, chunks };
      }

      const deflated = collect();
      await pipeline(Readable.from([text]), createDeflate(), deflated.sink);
      const rawDeflated = collect();
      await pipeline(Readable.from([text]), createDeflateRaw(), rawDeflated.sink);
      console.log(Buffer.isBuffer(deflated.chunks[0]), Buffer.isBuffer(rawDeflated.chunks[0]));
      const zlibBytes = (deflated.chunks[0] as any).length;
      const rawBytes = (rawDeflated.chunks[0] as any).length;
      console.log(zlibBytes > 0, zlibBytes < text.length, rawBytes > 0, rawBytes < text.length);

      const inflated = collect();
      await pipeline(Readable.from([deflated.chunks[0]]), createInflate(), inflated.sink);
      const rawInflated = collect();
      await pipeline(Readable.from([rawDeflated.chunks[0]]), createInflateRaw(), rawInflated.sink);
      console.log(String(inflated.chunks[0]) === text, String(rawInflated.chunks[0]) === text);
    `;
    expect(runProgram(source, { extensions: true })).toBe("true true\ntrue true true true\ntrue true");
  });

  it("decompresses gzip, zlib and raw-DEFLATE fixtures produced by Node", () => {
    const base = harness.workdir;
    const payload = "node zlib fixture ".repeat(50);
    const gzPath = join(base, `node-fix-${Math.random().toString(36).slice(2)}.gz`);
    const zlibPath = join(base, `node-fix-${Math.random().toString(36).slice(2)}.zlib`);
    const rawPath = join(base, `node-fix-${Math.random().toString(36).slice(2)}.raw`);
    const outPath = join(base, `node-fix-${Math.random().toString(36).slice(2)}.out`);
    writeFileSync(gzPath, gzipSync(payload));
    writeFileSync(zlibPath, deflateSync(payload));
    writeFileSync(rawPath, deflateRawSync(payload));
    const source = `
      import { readFileSync, createReadStream, createWriteStream } from "node:fs";
      import { gunzipSync, inflateSync, inflateRawSync, createGunzip } from "node:zlib";
      import { pipeline } from "node:stream/promises";
      const expected = ${JSON.stringify(payload)};
      console.log(gunzipSync(readFileSync(${JSON.stringify(gzPath)})).toString() === expected);
      console.log(inflateSync(readFileSync(${JSON.stringify(zlibPath)})).toString() === expected);
      console.log(inflateRawSync(readFileSync(${JSON.stringify(rawPath)})).toString() === expected);
      await pipeline(
        createReadStream(${JSON.stringify(gzPath)}),
        createGunzip(),
        createWriteStream(${JSON.stringify(outPath)}),
      );
    `;
    expect(runProgram(source, { extensions: true })).toBe("true\ntrue\ntrue");
    expect(readFileSync(outPath, "utf8")).toBe(payload);
  });
});
