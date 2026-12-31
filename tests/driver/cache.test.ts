import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { afterEach, describe, expect, it } from "vitest";
import { BuildCache, hashParts, hashString } from "../../src/driver/cache.js";

const directories: string[] = [];

function temporaryDirectory(): string {
  const directory = mkdtempSync(join(tmpdir(), "xbintsc-cache-"));
  directories.push(directory);
  return directory;
}

afterEach(() => {
  while (directories.length > 0) rmSync(directories.pop()!, { recursive: true, force: true });
});

describe("hashing", () => {
  it("is deterministic for the same content", () => {
    expect(hashString("hello")).toBe(hashString("hello"));
    expect(hashString("hello")).not.toBe(hashString("hellO"));
  });

  it("is injective across part boundaries", () => {
    // "ab"+"c" must not collide with "a"+"bc".
    expect(hashParts(["ab", "c"])).not.toBe(hashParts(["a", "bc"]));
  });
});

describe("BuildCache", () => {
  it("reports missing entries as not fresh", () => {
    const cache = new BuildCache(temporaryDirectory());
    expect(cache.isFresh("key", ["/does/not/exist"])).toBe(false);
  });

  it("treats an entry as fresh only while its outputs keep the recorded content", () => {
    const directory = temporaryDirectory();
    const output = join(directory, "out.bin");
    writeFileSync(output, "one");
    const cache = new BuildCache(directory);
    cache.record("key", [output]);
    expect(cache.isFresh("key", [output])).toBe(true);
    writeFileSync(output, "two");
    expect(cache.isFresh("key", [output])).toBe(false);
  });

  it("persists entries across instances", () => {
    const directory = temporaryDirectory();
    const output = join(directory, "artifact");
    writeFileSync(output, "x");
    const first = new BuildCache(directory);
    first.record("key", [output]);
    first.save();
    const second = new BuildCache(directory);
    expect(second.isFresh("key", [output])).toBe(true);
  });

  it("fingerprints directory outputs recursively", () => {
    const directory = temporaryDirectory();
    const bundle = join(directory, "App.app");
    mkdirSync(bundle);
    writeFileSync(join(bundle, "binary"), "one");
    const cache = new BuildCache(directory);
    cache.record("key", [bundle]);
    expect(cache.isFresh("key", [bundle])).toBe(true);
    writeFileSync(join(bundle, "binary"), "two");
    expect(cache.isFresh("key", [bundle])).toBe(false);
  });

  it("treats entries from before output fingerprints as stale", () => {
    const directory = temporaryDirectory();
    const output = join(directory, "artifact");
    writeFileSync(output, "x");
    writeFileSync(
      join(directory, "build-cache.json"),
      JSON.stringify({
        version: 1,
        entries: { key: { key: "key", outputs: [output], createdAt: 1 } },
      }),
    );
    expect(new BuildCache(directory).isFresh("key", [output])).toBe(false);
  });

  it("clears entries", () => {
    const directory = temporaryDirectory();
    const cache = new BuildCache(directory);
    cache.record("key", ["x"]);
    expect(cache.entries()).toHaveLength(1);
    cache.clear();
    expect(cache.entries()).toHaveLength(0);
  });

  it("survives a corrupt manifest", () => {
    const directory = temporaryDirectory();
    writeFileSync(join(directory, "build-cache.json"), "{ not json");
    const cache = new BuildCache(directory);
    expect(cache.entries()).toHaveLength(0);
  });
});
