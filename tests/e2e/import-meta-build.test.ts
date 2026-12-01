/**
 * `import.meta.build` reports the compiler that produced the binary.
 *
 * The stamp is written by the generator (see `emitMain`), so it is available
 * without any extension: the suite deliberately runs without `--ext node`.
 */

import { expect, it } from "vitest";
import { COMPILER_VERSION } from "../../src/driver/compiler.js";
import { describeE2E } from "./harness.js";

const TIMEOUT = 120000;

describeE2E("import.meta.build", (h) => {
  it("reports the compiler version and target stamped at build time", () => {
    const source = `
      const build = import.meta.build;
      console.log(typeof build, build.compiler, build.version, build.target);
    `;
    const target = `${process.platform}-${process.arch}`;
    const stdout = h.runProgram(source, { timeout: TIMEOUT });
    expect(stdout.split("\n")).toEqual([`object xbintsc ${COMPILER_VERSION} ${target}`]);
  });

  it("exists as an object value, so optional chaining and aliasing work", () => {
    const source = `
      const meta = import.meta;
      const build = meta.build;
      console.log(
        typeof meta,
        meta === import.meta,
        build?.compiler,
        import.meta?.build?.compiler,
        meta.build?.target,
      );
    `;
    const target = `${process.platform}-${process.arch}`;
    const stdout = h.runProgram(source, { timeout: TIMEOUT });
    expect(stdout.split("\n")).toEqual([`object true xbintsc xbintsc ${target}`]);
  });
});
