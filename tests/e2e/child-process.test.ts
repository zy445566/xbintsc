/**
 * Regression: `spawnSync` with a command path that contains spaces.
 *
 * MSVC's `_spawnvp` builds the child command line without quoting argv[0], so a
 * compiler installed under "C:\Program Files" reached the child as several
 * arguments ("Files\Microsoft", "Visual", …). It only showed up with a real
 * compile (an argument list long enough that clang did not short-circuit on
 * `--version`), which is exactly what a self-hosted `xbintsc` does on Windows.
 */

import { execFileSync } from "node:child_process";
import { expect, it } from "vitest";
import { resolveToolchain } from "../../src/driver/toolchain-provider.js";
import { toPosixPath } from "../platform.js";
import { describeE2E } from "./harness.js";

/** The resolved clang absolute path, or a `where clang` hit, when it has a space. */
function clangPathWithSpace(): string | undefined {
  if (process.platform !== "win32") return undefined;
  try {
    const resolved = resolveToolchain().clang;
    if (resolved.includes(" ")) return resolved;
  } catch {
    // Fall through to `where`.
  }
  try {
    const output = execFileSync("where", ["clang"], { encoding: "utf8" });
    return output
      .split(/\r?\n/)
      .map((line) => line.trim())
      .find((line) => line.length > 0 && line.includes(" "));
  } catch {
    return undefined;
  }
}

const spacedClang = clangPathWithSpace();

describeE2E("child_process.spawnSync", (harness) => {
  it.skipIf(spacedClang === undefined)("runs a command whose path contains spaces", () => {
    const directory = toPosixPath(harness.workdir);
    const clang = toPosixPath(spacedClang!);
    const source = `
import { existsSync, writeFileSync } from "node:fs";
import { spawnSync } from "node:child_process";

const directory = ${JSON.stringify(directory)};
writeFileSync(directory + "/probe.c", "int probe(void) { return 7; }\\n");
const result = spawnSync(
  ${JSON.stringify(clang)},
  ["-x", "c", "-c", directory + "/probe.c", "-o", directory + "/probe.o"],
  { encoding: "utf8" },
);
console.log(result.status, existsSync(directory + "/probe.o"));
`;
    const output = harness.runProgram(source, { extensions: true });
    expect(output).toBe("0 true");
  });

  it("writes to a child's stdin pipe", () => {
    const source = `
      import { spawn } from "node:child_process";
      if (process.argv.includes("xb-stdin-child")) {
        let data = "";
        process.stdin.on("data", (d: Buffer) => { data += d.toString(); });
        process.stdin.on("end", () => { console.log("child-got:" + data.trim()); });
      } else {
        const child = spawn(process.argv[0], ["xb-stdin-child"], { stdio: ["pipe", "pipe", "pipe"] });
        let out = "";
        child.stdout.on("data", (d: Buffer) => { out += d.toString(); });
        child.on("close", (code: number) => console.log(code, JSON.stringify(out.trim())));
        child.stdin.end("hello-stdin\\n");
      }
    `;
    const output = harness.runProgram(source, { extensions: true });
    expect(output).toBe('0 "child-got:hello-stdin"');
  });

  it("keeps the ChildProcess prototype alive between children", () => {
    // `xt_child_process_proto()` cached its prototype in a static slot that was
    // never registered as a GC root. The prototype stayed reachable only through
    // live children, so a collection after the first child finished swept it and
    // the next `spawn()` handed back a child with no prototype methods: the
    // following `.once()` threw "object has no callable method 'once'". Every
    // cached prototype in the runtime is a root; this one was the exception.
    const source = `
      import { spawn } from "node:child_process";

      if (process.argv.includes("xb-gc-child")) {
        console.log("child-wake");
      } else {
        const runChild = async (): Promise<void> => {
          const child = spawn(process.argv[0], ["xb-gc-child"], { stdio: ["ignore", "pipe", "pipe"] });
          child.once("exit", () => {});
          child.stdout?.once("end", () => {});
          child.stderr?.once("end", () => {});
          await new Promise<void>((resolve) => child.once("close", () => resolve()));
        };
        await runChild();
        // Unreachable garbage: a collection here sweeps the finished child and,
        // without the prototype as a root, the prototype only it kept alive.
        const churn: string[] = [];
        for (let i = 0; i < 200; i++) churn.push("x".repeat(256) + i);
        await runChild();
        console.log("ok " + churn.length);
      }
    `;
    const output = harness.runProgram(source, {
      extensions: true,
      env: { XT_GC_THRESHOLD: "1" },
    });
    expect(output).toBe("ok 200");
  });
});
