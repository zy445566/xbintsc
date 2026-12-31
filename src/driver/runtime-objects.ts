/**
 * Compiling the C runtime (and every extension's C sources) into linkable
 * objects, reusing cached objects keyed by the source/header content hash.
 *
 * `RUNTIME_SOURCES` is the list of core translation units. A feature that adds
 * a runtime file adds one line here and nowhere else.
 */

import { existsSync, readFileSync, readdirSync } from "node:fs";
import { basename, join, resolve, sep } from "node:path";
import type { ExtensionRegistry } from "../extensions/registry.js";
import type { ResolvedLinkFeature } from "./link-features.js";
import { hashParts } from "./cache.js";
import { freshRuntimeLibrary, runtimeLibDirs, runtimeSourceFingerprint } from "./runtime-lib.js";
import { compileC, optimizationFlags, RUNTIME_CFLAGS, sysrootFlags, type PgoMode, type Runner } from "./toolchain.js";
import { COMPILER_VERSION } from "./version.js";

/** Core runtime translation units (each compiled and cached independently). */
export const RUNTIME_SOURCES = [
  "xt_alloc.c",
  "xt_gc_stack.c",
  "xt_values.c",
  "xt_bigint.c",
  "xt_containers.c",
  "xt_weak.c",
  "xt_module_values.c",
  "xt_webassembly.c",
  "xt_typed_array.c",
  "xt_stdlib.c",
  "xt_stdlib2.c",
  "xt_promise.c",
  "xt_promise_finally.c",
  "xt_promise_static.c",
  "xt_async.c",
  "xt_loop.c",
  "xt_async_io.c",
  "xt_exit.c",
  "xt_intl.c",
  "xt_generator.c",
  "xt_coroutine.c",
  "xt_fetch.c",
  "xt_web_abort.c",
  "xt_proxy.c",
  "xt_gc_verify.c",
  "xt_symbol.c",
  "xt_builtins.c",
  "xt_constructors.c",
  "xt_structured_clone.c",
  "xt_performance.c",
  "xt_profile.c",
  "xt_pool.c",
  "xt_gc_release.c",
  "xt_random.c",
  "xt_crypto.c",
  "xt_text_codec.c",
  "xt_streams.c",
  "xt_url.c",
  "xt_url_object.c",
  "xt_array_buffer.c",
  "xt_io.c",
  "xt_build.c",
  "xt_protocol_registry.c",
  /* Worker transport. It lives in the core runtime (not in an extension's
   * sources) because both `node:worker_threads` and the `webworker` extension
   * link it; a single definition avoids duplicate symbols when both are
   * enabled. Unused members are dropped by the linker's section GC. */
  "worker/worker_platform.c",
  "worker/worker_wire.c",
  "worker/worker_codec.c",
  "worker/worker_core.c",
  "worker/worker_transport.c",
  "worker/worker_api.c",
  "worker/worker_ports.c",
] as const;

export interface RuntimeObjects {
  readonly runtimeObjects: readonly string[];
  readonly extensionObjects: readonly string[];
  /** Objects/archives contributed by active optional link features. */
  readonly featureObjects: readonly string[];
  /** Pre-built C++/Rust objects and archives contributed by native extensions. */
  readonly nativeObjects: readonly string[];
  /**
   * The prebuilt `core`/`ext_<name>` archives this link used. Empty when the
   * runtime was compiled from source. The driver retries a failed link without
   * them, so it has to know whether the first attempt used any.
   */
  readonly prebuiltArchives: readonly string[];
}

export interface RuntimeObjectsOptions {
  readonly runner: Runner;
  readonly clang: string;
  /** Parsed `clang --version`; part of the object cache key. */
  readonly clangVersion?: string;
  readonly runtimeDir: string;
  readonly cacheDir: string;
  readonly registry: ExtensionRegistry;
  readonly preferPrebuilt: boolean;
  readonly env: Record<string, string>;
  /** macOS SDK for `-isysroot`; part of the object cache key. */
  readonly sdkRoot?: string;
  readonly lto: boolean;
  readonly pgo: PgoMode | undefined;
  readonly pgoDir: string;
  /** Optional link features selected for this program. */
  readonly features?: readonly ResolvedLinkFeature[];
  /** Override the folders searched for prebuilt archives (defaults to the
   * runtime's `lib/<os>-<arch>` plus the installed platform package). */
  readonly runtimeLibDirs?: readonly string[];
}

/**
 * Compile the core runtime and every extension source, reusing cached object
 * files keyed on the C source hash. Returns the object paths to link.
 *
 * When `preferPrebuilt` is set, a shipped static archive
 * (`runtime/lib/<os>-<arch>/{core,ext_<name>}.a`) is used instead of compiling
 * that group's C sources. Missing archives fall back to compiling the sources.
 */
export function ensureRuntimeObjects(options: RuntimeObjectsOptions): RuntimeObjects {
  const { runner, clang, clangVersion, runtimeDir, cacheDir, registry, preferPrebuilt, env, lto, pgo, pgoDir } = options;
  const optimization = optimizationFlags(lto, pgo, pgoDir);
  /* The sysroot joins the extra flags (and therefore the cache key): objects
     compiled against a different SDK are a different artifact. */
  const compileFlags = [...optimization, ...sysrootFlags(options.sdkRoot)];
  /* Runtime objects depend on the shared headers (rt.h/rt_internal.h/...) and
     the `#include`d implementation fragments (`.inc`), so any change to them
     must invalidate every cached object. Hash them all. */
  const headerParts: string[] = [];
  const collectHeaders = (dir: string): void => {
    for (const entry of readdirSync(dir, { withFileTypes: true })) {
      const full = join(dir, entry.name);
      if (entry.isDirectory()) collectHeaders(full);
      else if (entry.name.endsWith(".h") || entry.name.endsWith(".inc")) headerParts.push(readFileSync(full, "utf8"));
    }
  };
  collectHeaders(runtimeDir);
  /* The link features compile vendors from `vendor/`, so their headers must
   * invalidate objects just like the runtime's own (the packages are sibling to
   * `runtime/`, and absent in a checkout that has not run `npm run vendor`). */
  const vendorDir = resolve(runtimeDir, "..", "vendor");
  for (const name of ["miniz", "sqlite3", "wasm3", "utf8proc"]) {
    const dir = join(vendorDir, name);
    if (existsSync(dir)) collectHeaders(dir);
  }
  const headerStamp = hashParts(headerParts);

  const compileOne = (
    sourcePath: string,
    tag: string,
    includeDirs: readonly string[],
    extraCompileFlags: readonly string[] = [],
  ): string => {
    const body = readFileSync(sourcePath, "utf8");
    const flags = [...compileFlags, ...extraCompileFlags];
    const key = hashParts([
      "runtime",
      COMPILER_VERSION,
      RUNTIME_CFLAGS.join(" "),
      flags.join(" "),
      includeDirs.join(";"),
      tag,
      headerStamp,
      body,
      clang,
      clangVersion ?? "",
      process.platform,
    ]);
    const objectPath = join(cacheDir, `${tag}-${key}.o`);
    if (!existsSync(objectPath)) {
      compileC(runner, clang, sourcePath, objectPath, includeDirs, env, flags);
    }
    return objectPath;
  };

  const runtimeInclude = [runtimeDir];
  /* A shipped archive is only used when it was built from the sources on disk;
   * a stale one links silently and the program runs an old runtime. */
  const fingerprint = runtimeSourceFingerprint(runtimeDir, COMPILER_VERSION, RUNTIME_CFLAGS);
  const staleArchives: string[] = [];
  const prebuilt = (name: string): string | undefined => {
    if (!preferPrebuilt) return undefined;
    const found = freshRuntimeLibrary(name, options.runtimeLibDirs ?? runtimeLibDirs(), fingerprint);
    if (found.stale !== undefined) staleArchives.push(found.stale);
    return found.path;
  };
  const coreArchive = prebuilt("core");
  const runtimeObjects = coreArchive
    ? [coreArchive]
    : RUNTIME_SOURCES.map((source) => compileOne(join(runtimeDir, source), basename(source, ".c"), runtimeInclude));

  /** Prebuilt archives this link uses; the driver retries without them. */
  const prebuiltArchives: string[] = coreArchive ? [coreArchive] : [];

  const extensionObjects: string[] = [];
  const seen = new Set<string>();
  for (const extension of registry.all()) {
    const sources = extension.runtimeSources ? extension.runtimeSources() : [];
    if (sources.length === 0) continue;
    const archive = prebuilt(`ext_${extension.name}`);
    if (archive) {
      extensionObjects.push(archive);
      prebuiltArchives.push(archive);
      continue;
    }
    for (const sourcePath of sources) {
      const dedupeKey = resolve(sourcePath);
      if (seen.has(dedupeKey)) continue;
      seen.add(dedupeKey);
      extensionObjects.push(
        compileOne(sourcePath, `ext_${extensionObjects.length}_${basename(sourcePath, ".c")}`, runtimeInclude),
      );
    }
  }
  if (staleArchives.length > 0) {
    /* Once per process: the archives stay stale until `npm run runtime` . */
    process.stderr.write(
      "xbintsc: prebuilt runtime archive is stale (the runtime sources changed); compiling the C runtime from source\n",
    );
  }
  // A native archive may be shared by several manifests; link each once.
  const featureObjects: string[] = [];
  for (const feature of options.features ?? []) {
    /* A feature that compiles a vendored library needs `vendor/` on the include
     * path for its bridge (`sqlite3/sqlite3.h`, `miniz/miniz.h`). */
    const usesVendor = feature.runtimeSources.some((sourcePath) =>
      resolve(sourcePath).startsWith(`${vendorDir}${sep}`),
    );
    const featureInclude = usesVendor ? [runtimeDir, vendorDir] : runtimeInclude;
    /* Feature bridges are always compiled: they are not part of any prebuilt
     * archive, and their references are what make the linker extract the
     * feature's implementation. */
    for (const sourcePath of feature.runtimeSources) {
      const dedupeKey = resolve(sourcePath);
      if (seen.has(dedupeKey)) continue;
      seen.add(dedupeKey);
      extensionObjects.push(
        compileOne(
          sourcePath,
          `feature_${feature.name}_${basename(sourcePath, ".c")}`,
          featureInclude,
          feature.compileFlags,
        ),
      );
    }
    featureObjects.push(...feature.nativeObjects);
  }
  return {
    runtimeObjects,
    extensionObjects,
    featureObjects: [...new Set(featureObjects)],
    nativeObjects: [...new Set(registry.nativeObjects())],
    prebuiltArchives,
  };
}
