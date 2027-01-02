import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { afterEach, describe, expect, it } from "vitest";
import { mergeProfiles } from "../../scripts/coverage-runtime.js";

const directories: string[] = [];

afterEach(() => {
  while (directories.length > 0) rmSync(directories.pop()!, { recursive: true, force: true });
});

function temporaryDirectory(): string {
  const directory = mkdtempSync(join(tmpdir(), "xbintsc-coverage-"));
  directories.push(directory);
  return directory;
}

/** A stand-in llvm-profdata: profraw files whose contents start with "bad"
 * make a whole merge fail, like a truncated instrumentation profile. */
function fakeRunner() {
  return (_command: string, args: readonly string[]) => {
    const outputIndex = args.indexOf("-o");
    const output = args[outputIndex + 1]!;
    const inputs = args.slice(1, outputIndex).filter((arg) => arg !== "-sparse");
    const contents = inputs.map((file) => readFileSync(file, "utf8"));
    if (contents.some((text) => text.startsWith("bad"))) {
      return { status: 1, stdout: "", stderr: "invalid instrumentation profile data\n" };
    }
    writeFileSync(output, contents.join(""));
    return { status: 0, stdout: "", stderr: "" };
  };
}

describe("mergeProfiles", () => {
  it("skips corrupt profiles and merges the readable ones", () => {
    const directory = temporaryDirectory();
    const inputs = ["one", "bad", "two"].map((name, index) => {
      const file = join(directory, `p${index}.profraw`);
      writeFileSync(file, name === "bad" ? "bad header" : name);
      return file;
    });
    const output = join(directory, "runtime.profdata");
    const warnings: string[] = [];
    mergeProfiles("llvm-profdata", inputs, output, directory, {
      run: fakeRunner(),
      warn: (message) => warnings.push(message),
    });
    expect(readFileSync(output, "utf8")).toBe("onetwo");
    expect(warnings.some((message) => message.includes("skipping unreadable profile"))).toBe(true);
  });

  it("handles more than one chunk", () => {
    const directory = temporaryDirectory();
    const inputs = Array.from({ length: 130 }, (_, index) => {
      const file = join(directory, `p${index}.profraw`);
      writeFileSync(file, `x${index}`);
      return file;
    });
    const output = join(directory, "runtime.profdata");
    mergeProfiles("llvm-profdata", inputs, output, directory, { run: fakeRunner(), warn: () => {} });
    expect(readFileSync(output, "utf8")).toContain("x129");
    expect(existsSync(output)).toBe(true);
  });
});
