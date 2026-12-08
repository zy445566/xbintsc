/**
 * Import-attribute loading (`with { type: … }`): type-driven resolution and
 * the asset modules the bundler synthesises.
 */

import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { afterEach, describe, expect, it } from "vitest";
import { bundleModules } from "../../src/driver/modules.js";
import { DiagnosticBag, DiagnosticCode } from "../../src/diagnostics/diagnostic.js";

const directories: string[] = [];

function writeFiles(files: Record<string, string>): string {
  const directory = mkdtempSync(join(tmpdir(), "xbintsc-attributes-"));
  directories.push(directory);
  for (const [name, content] of Object.entries(files)) {
    const path = join(directory, name);
    mkdirSync(dirname(path), { recursive: true });
    writeFileSync(path, content);
  }
  return directory;
}

function bundle(entry: string): { result: ReturnType<typeof bundleModules>; bag: DiagnosticBag } {
  const bag = new DiagnosticBag();
  const result = bundleModules(entry, bag, new Set(), {});
  return { result, bag };
}

afterEach(() => {
  while (directories.length > 0) rmSync(directories.pop()!, { recursive: true, force: true });
});

describe("import attributes", () => {
  it("probes the extension named by the type", () => {
    const directory = writeFiles({
      "data.json": '{"answer": 42}',
      /* A same-named TypeScript module must not win over `type: "json"`. */
      "data.ts": "export default { answer: 0 };",
      "main.ts": 'import data from "./data" with { type: "json" };\nconsole.log(data.answer);',
    });
    const { result, bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(false);
    expect(result?.moduleCount).toBe(2);
    expect(result?.text).toContain('{"answer": 42}');
  });

  it("bundles text, css, bytes and wasm assets as modules", () => {
    const directory = writeFiles({
      "note.txt": "hello",
      "style.css": "body { color: red; }",
      "blob.bin": "abc",
      "add.wasm": "\0asm",
      "main.ts": [
        'import note from "./note.txt" with { type: "text" };',
        'import style from "./style" with { type: "css" };',
        'import blob from "./blob" with { type: "bytes" };',
        'import wasm from "./add" with { type: "wasm" };',
        "console.log(note.length, style.length, blob.length, wasm.length);",
      ].join("\n"),
    });
    const { result, bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(false);
    expect(result?.moduleCount).toBe(5);
    expect(result?.text).toContain('export default "hello"');
    expect(result?.text).toContain('export default "body { color: red; }"');
    expect(result?.text).toContain("atob(");
  });

  it("applies import attributes to re-exports", () => {
    const directory = writeFiles({
      "data.json": '{"answer": 42}',
      "barrel.ts": 'export { default as config } from "./data" with { type: "json" };',
      "main.ts": 'import { config } from "./barrel";\nconsole.log(config.answer);',
    });
    const { result, bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(false);
    expect(result?.moduleCount).toBe(3);
  });

  it("resolves a dynamic import that carries attributes", () => {
    const directory = writeFiles({
      "data.json": '{"answer": 42}',
      "main.ts": 'import("./data", { with: { type: "json" } }).then((m) => console.log(m.default.answer));',
    });
    const { result, bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(false);
    expect(result?.moduleCount).toBe(2);
  });

  it("rejects an unsupported import type", () => {
    const directory = writeFiles({
      "data.json": "{}",
      "main.ts": 'import data from "./data.json" with { type: "yaml" };\nconsole.log(data);',
    });
    const { bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(true);
    expect(bag.diagnostics.some((d) => d.code === DiagnosticCode.InvalidImportAttribute)).toBe(true);
  });

  it("rejects one specifier that resolves to two files", () => {
    const directory = writeFiles({
      "data.json": '{"answer": 42}',
      "data.ts": "export default 0;",
      "main.ts": 'import data from "./data" with { type: "json" };\nimport other from "./data";\nconsole.log(data.answer, other);',
    });
    const { bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(true);
    expect(bag.diagnostics.some((d) => d.code === DiagnosticCode.InvalidImportAttribute)).toBe(true);
  });

  it("rejects importing one file as two different types", () => {    const directory = writeFiles({
      "data.json": '{"answer": 42}',
      "text.ts": 'import text from "./data.json" with { type: "text" };\nexport default text;',
      "main.ts": 'import data from "./data.json" with { type: "json" };\nimport text from "./text";\nconsole.log(data.answer, text);',
    });
    const { bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(true);
    expect(bag.diagnostics.some((d) => d.code === DiagnosticCode.InvalidImportAttribute)).toBe(true);
  });

  it("reports malformed JSON in a typed JSON module", () => {
    const directory = writeFiles({
      "data.json": "{ not json",
      "main.ts": 'import data from "./data.json" with { type: "json" };\nconsole.log(data);',
    });
    const { bag } = bundle(join(directory, "main.ts"));
    expect(bag.hasErrors).toBe(true);
    expect(bag.diagnostics.some((d) => d.message.includes("Invalid JSON module"))).toBe(true);
  });
});
