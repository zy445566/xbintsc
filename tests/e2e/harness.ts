/**
 * Shared harness for the end-to-end tests that compile TypeScript all the way
 * to a native binary and run it. Suites are skipped automatically when no
 * clang-compatible compiler is available.
 */

import { mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { dirname, join } from "node:path";
import { spawnSync } from "node:child_process";
import { afterAll, beforeAll, describe, expect } from "vitest";
import { build } from "../../src/driver/compiler.js";
import { createDefaultRegistry } from "../../src/extensions/registry.js";
import { nodeExtension } from "../../src/extensions/node/index.js";
import { webworkerExtension } from "../../src/extensions/webworker/index.js";
import {
  hasClang,
  hasVendoredSource,
  vendoredSkipMessage,
  type VendoredSource,
} from "../helpers.js";
import { normalizeEol } from "../platform.js";

const describeWithClang = hasClang() ? describe : describe.skip;

export interface RunOptions {
  /** Link the Node compatibility extension. */
  extensions?: boolean;
  /** Link the Web Worker extension (`--ext webworker`). */
  webworker?: boolean;
  /** Link features to force on (`--feature`). */
  features?: string[];
  /** Link features to keep out even when the scan detects them (`--no-feature`). */
  noFeatures?: string[];
  /** Entry file base name; defaults to a random name. */
  name?: string;
  /** Force a fresh build, bypassing the whole-program cache. */
  force?: boolean;
  /** Child-process timeout in milliseconds. */
  timeout?: number;
  /** Extra modules written next to the entry file, keyed by relative path. */
  files?: Record<string, string>;
  /** Extra environment variables for the compiled binary (e.g. XT_GC_THRESHOLD). */
  env?: Record<string, string>;
  /** Text fed to the child's standard input (for `readline` and stdin tests). */
  input?: string;
  /**
   * Return stdout/stderr exactly as captured. By default CRLF is normalised to
   * LF: the runtime opens stdout in binary mode on Windows, so a CRLF a test
   * sees normally came from a child process or another host text layer, not
   * from the language. Byte-level assertions (the UTF-8 output tests) opt out.
   */
  raw?: boolean;
}

export interface RunResult {
  stdout: string;
  stderr: string;
  status: number | null;
}

export interface NodeRunOptions {
  /** Entry file base name; defaults to a random name. */
  name?: string;
  /** Child-process timeout in milliseconds. */
  timeout?: number;
  /** Extra modules written next to the entry file, keyed by relative path. */
  files?: Record<string, string>;
  /** Text fed to the child's standard input. */
  input?: string;
  /** See {@link RunOptions.raw}. */
  raw?: boolean;
}

export interface E2EHarness {
  /** Scratch directory shared by the tests in the calling suite. */
  readonly workdir: string;
  /** Compile and run `source`, asserting a clean build and zero exit status. */
  runProgram(source: string, options?: RunOptions): string;
  /** Compile and run `source` without asserting the exit status. */
  runProgramFull(source: string, options?: RunOptions): RunResult;
  /**
   * Run `source` under Node (through the `tsx` loader) and return its trimmed
   * stdout. Differential cases should print canonical `JSON.stringify` output
   * so console formatting never masks a real difference.
   */
  runNodeProgram(source: string, options?: NodeRunOptions): string;
  /**
   * Compile `source` with xbintsc and run it under Node, asserting both produce
   * byte-identical stdout. This is the core differential-testing primitive.
   */
  expectSameOutputAsNode(source: string, options?: RunOptions): void;
}

/**
 * Declare a suite of end-to-end compilation tests. The `define` callback runs
 * inside the `describe` scope and receives the shared harness, so suites can
 * register `it(...)` cases directly.
 */
export interface E2EOptions {
  tmpPrefix?: string;
  /** Third-party trees the suite compiles; a missing checkout skips it. */
  requiresVendor?: VendoredSource | readonly VendoredSource[];
}

export function describeE2E(
  name: string,
  define: (harness: E2EHarness) => void,
  options: E2EOptions = {},
): void {
  const required: readonly VendoredSource[] =
    options.requiresVendor === undefined
      ? []
      : typeof options.requiresVendor === "string"
        ? [options.requiresVendor]
        : options.requiresVendor;
  const missing = required.filter((source) => !hasVendoredSource(source));
  let describeSuite = describeWithClang;
  if (missing.length > 0) {
    for (const source of missing) console.warn(vendoredSkipMessage(source));
    describeSuite = describe.skip;
  }
  describeSuite(name, () => {
    let workdir: string;
    let cacheDir: string;

    beforeAll(() => {
      workdir = mkdtempSync(join(tmpdir(), options.tmpPrefix ?? "xbintsc-e2e-"));
      cacheDir = join(workdir, ".cache");
    });

    afterAll(() => {
      rmSync(workdir, { recursive: true, force: true });
    });

    const writeProgramFiles = (files: Record<string, string>): void => {
      for (const [relative, contents] of Object.entries(files)) {
        const path = join(workdir, relative);
        mkdirSync(dirname(path), { recursive: true });
        writeFileSync(path, contents);
      }
    };

    /** Host text-mode translation is not part of the language; drop it unless
     *  the test explicitly asked for the captured bytes. */
    const capture = (text: string | null, raw: boolean | undefined): string => {
      const value = text ?? "";
      return raw === true ? value : normalizeEol(value);
    };

    const runProgramFull = (source: string, runOptions: RunOptions = {}): RunResult => {
      const entry = join(workdir, `${runOptions.name ?? `program_${Math.random().toString(36).slice(2)}`}.ts`);
      writeProgramFiles(runOptions.files ?? {});
      writeFileSync(entry, source);
      const extensions = (() => {
        if (!runOptions.extensions && !runOptions.webworker) return undefined;
        const registry = createDefaultRegistry();
        if (runOptions.extensions) registry.register(nodeExtension);
        if (runOptions.webworker) registry.register(webworkerExtension);
        return registry;
      })();
      const result = build(entry, {
        emit: "exe",
        outDir: join(workdir, "out"),
        cacheDir,
        extensions,
        ...(runOptions.features ? { features: runOptions.features } : {}),
        ...(runOptions.noFeatures ? { noFeatures: runOptions.noFeatures } : {}),
        ...(runOptions.force ? { force: true } : {}),
      });
      expect(result.diagnostics.filter((d) => d.category === "error")).toEqual([]);
      const executed = spawnSync(result.outputPath, [], {
        encoding: "utf8",
        ...(runOptions.env ? { env: { ...process.env, ...runOptions.env } } : {}),
        ...(runOptions.input !== undefined ? { input: runOptions.input } : {}),
        ...(runOptions.timeout ? { timeout: runOptions.timeout } : {}),
      });
      return {
        stdout: capture(executed.stdout, runOptions.raw),
        stderr: capture(executed.stderr, runOptions.raw),
        status: executed.status,
      };
    };

    const runNodeProgram = (source: string, runOptions: NodeRunOptions = {}): string => {
      const entry = join(workdir, `${runOptions.name ?? `node_${Math.random().toString(36).slice(2)}`}.ts`);
      writeProgramFiles(runOptions.files ?? {});
      writeFileSync(entry, source);
      const executed = spawnSync(process.execPath, ["--import", "tsx", entry], {
        encoding: "utf8",
        ...(runOptions.input !== undefined ? { input: runOptions.input } : {}),
        ...(runOptions.timeout ? { timeout: runOptions.timeout } : {}),
      });
      expect(executed.status).toBe(0);
      return capture(executed.stdout, runOptions.raw).trim();
    };

    const harness: E2EHarness = {
      get workdir() {
        return workdir;
      },
      runProgram(source: string, runOptions: RunOptions = {}): string {
        const result = runProgramFull(source, runOptions);
        expect(result.status).toBe(0);
        return result.stdout.trim();
      },
      runProgramFull,
      runNodeProgram,
      expectSameOutputAsNode(source: string, runOptions: RunOptions = {}): void {
        const ours = harness.runProgram(source, runOptions);
        const theirs = runNodeProgram(source, {
          ...(runOptions.name ? { name: runOptions.name } : {}),
          ...(runOptions.timeout ? { timeout: runOptions.timeout } : {}),
          ...(runOptions.files ? { files: runOptions.files } : {}),
          ...(runOptions.raw ? { raw: true } : {}),
        });
        expect(ours).toBe(theirs);
      },
    };

    define(harness);
  });
}
