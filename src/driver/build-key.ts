/**
 * The incremental-cache key.
 *
 * Everything that can change the produced binary belongs here: compiler
 * version, source text, emit kind, optimization/LTO/PGO mode, platform,
 * extension and runtime fingerprints, and the embedded application metadata.
 * A feature that adds such an input edits this module (and the call site),
 * not the build orchestration.
 */

import type { ExtensionRegistry } from "../extensions/registry.js";
import { hashParts } from "./cache.js";
import { FingerprintCache } from "./fingerprint-cache.js";
import type { AppConfig } from "./config.js";
import {
  compilerFingerprint,
  registryFingerprint,
  runtimeFingerprint,
  vendoredRuntimeFingerprint,
} from "./fingerprint.js";
import { COMPILER_VERSION } from "./version.js";
import type { IconInfo } from "./icon.js";
import type { ResolvedStorage } from "./storage.js";
import type { PgoMode } from "./toolchain.js";

export interface CacheKeyInput {
  /** The text the build compiled: the entry source, or the bundled module text. */
  readonly sourceText: string;
  readonly emit: string;
  readonly optimize: string;
  /** Host architecture; a shared cache must not serve an x64 binary to arm64. */
  readonly arch: string;
  readonly registry: ExtensionRegistry;
  readonly runtimeDir: string;
  /** Directory for the persistent per-file fingerprint cache. */
  readonly cacheDir?: string;
  readonly icon?: IconInfo;
  readonly app: AppConfig;
  /** Storage backend/path embedded into the binary (storage extension). */
  readonly storage: ResolvedStorage;
  readonly debug: boolean;
  readonly lto: boolean;
  /** Whether the semantic checker ran (default true). */
  readonly check?: boolean;
  readonly pgo?: PgoMode;
  readonly pgoDir: string;
  /** Active optional link features; they change which objects/archives link. */
  readonly features?: readonly string[];
  /**
   * The compiler the build will invoke. `undefined` for `emit: "ir"`, which
   * needs no toolchain. A different clang/SDK produces a different binary, so
   * it must invalidate the cache.
   */
  readonly toolchain?: CacheKeyToolchain;
}

/** The toolchain inputs that change the linked output. */
export interface CacheKeyToolchain {
  readonly clang: string;
  /** Parsed `clang --version`; an in-place compiler upgrade changes the output. */
  readonly version?: string;
  readonly sdkRoot?: string;
  readonly linkerArgs: readonly string[];
}

/** Hash every input that can change the produced binary. */
export function buildCacheKey(input: CacheKeyInput): string {
  const { app, icon, pgo, storage, toolchain } = input;
  const fingerprints = new FingerprintCache(input.cacheDir, COMPILER_VERSION);
  const key = hashParts([
    COMPILER_VERSION,
    compilerFingerprint(fingerprints),
    input.sourceText,
    input.emit,
    input.optimize,
    process.platform,
    input.arch,
    toolchain?.clang ?? "",
    toolchain?.version ?? "",
    toolchain?.sdkRoot ?? "",
    [...(toolchain?.linkerArgs ?? [])].join(" "),
    registryFingerprint(input.registry),
    runtimeFingerprint(input.runtimeDir, fingerprints),
    vendoredRuntimeFingerprint(input.runtimeDir, fingerprints),
    icon ? hashParts(["icon", icon.format, Buffer.from(icon.bytes).toString("base64")]) : "",
    app.name ?? "",
    String(app.bundle ?? false),
    app.bundleId ?? "",
    String(app.console === true),
    storage.backend,
    storage.path,
    String(input.debug),
    String(input.lto),
    String(input.check !== false),
    pgo ?? "",
    pgo ? input.pgoDir : "",
    [...(input.features ?? [])].sort().join(","),
  ]);
  fingerprints.save();
  return key;
}
