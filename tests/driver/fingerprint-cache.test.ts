import { createHash } from "node:crypto";
import { mkdtempSync, readFileSync, rmSync, utimesSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { afterEach, describe, expect, it } from "vitest";
import { FingerprintCache } from "../../src/driver/fingerprint-cache.js";

const directories: string[] = [];

function temporaryDirectory(): string {
  const directory = mkdtempSync(join(tmpdir(), "xbintsc-fingerprint-"));
  directories.push(directory);
  return directory;
}

afterEach(() => {
  while (directories.length > 0) rmSync(directories.pop()!, { recursive: true, force: true });
});

function digest(path: string): string {
  return createHash("sha256").update(readFileSync(path)).digest("hex");
}

describe("FingerprintCache", () => {
  it("reuses unchanged file digests and reads changed files again", () => {
    const directory = temporaryDirectory();
    const file = join(directory, "source.c");
    const cacheDirectory = join(directory, ".cache");
    const files = [{ part: "source.c", path: file }];
    writeFileSync(file, "int one(void) { return 1; }");

    let reads = 0;
    const countingDigest = (path: string): string => {
      reads++;
      return digest(path);
    };

    const first = new FingerprintCache(cacheDirectory, "1.0.0");
    const fingerprint = first.fingerprint("runtime:test", files, countingDigest);
    expect(reads).toBe(1);
    first.save();

    const second = new FingerprintCache(cacheDirectory, "1.0.0");
    reads = 0;
    expect(second.fingerprint("runtime:test", files, countingDigest)).toBe(fingerprint);
    expect(reads).toBe(0);

    writeFileSync(file, "int two(void) { return 2; }");
    /* Windows timestamps can have coarse granularity; a same-size rewrite in
     * the same clock tick would otherwise keep the old stat stamp. Move the
     * mtime forward explicitly so this tests cache invalidation, not clock
     * resolution. */
    const later = new Date(Date.now() + 10_000);
    utimesSync(file, later, later);
    reads = 0;
    const updated = second.fingerprint("runtime:test", files, countingDigest);
    expect(reads).toBe(1);
    expect(updated).not.toBe(fingerprint);
    second.save();

    const third = new FingerprintCache(cacheDirectory, "1.0.0");
    reads = 0;
    expect(third.fingerprint("runtime:test", files, countingDigest)).toBe(updated);
    expect(reads).toBe(0);
  });

  it("invalidates a persisted cache when the compiler version changes", () => {
    const directory = temporaryDirectory();
    const file = join(directory, "source.c");
    const cacheDirectory = join(directory, ".cache");
    const files = [{ part: "source.c", path: file }];
    writeFileSync(file, "int one(void) { return 1; }");

    const first = new FingerprintCache(cacheDirectory, "1.0.0");
    first.fingerprint("runtime:test", files, digest);
    first.save();

    let reads = 0;
    const upgraded = new FingerprintCache(cacheDirectory, "2.0.0");
    upgraded.fingerprint("runtime:test", files, (path) => {
      reads++;
      return digest(path);
    });
    expect(reads).toBe(1);
  });
});
