/**
 * The build driver: source file in, native binary out.
 *
 * Pipeline: read -> parse -> bind/check -> LLVM IR -> object -> link.
 * The runtime (and any registered extension sources) are compiled once and
 * cached, and the whole build is skipped when the incremental cache says
 * nothing relevant changed.
 *
 * This module only orchestrates the phases. The front end lives in
 * `frontend.ts`, cache-key inputs in `build-key.ts`, runtime compilation in
 * `runtime-objects.ts`, platform artifacts in `app-artifacts.ts`, and the
 * version constant in `version.ts`.
 */

import { mkdirSync, writeFileSync } from "node:fs";
import { basename, dirname, extname, join, resolve } from "node:path";
import { DiagnosticBag, DiagnosticCode } from "../diagnostics/diagnostic.js";
import { generate } from "../codegen/llvm.js";
import { createDefaultRegistry } from "../extensions/registry.js";
import { BuildCache } from "./cache.js";
import { findRuntimeDir, platformSlug } from "./paths.js";
import { resolveToolchain, type ResolvedToolchain } from "./toolchain-provider.js";
import { readIcon, IconError, type IconInfo } from "./icon.js";
import { ensureStorageObject, resolveStorage } from "./storage.js";
import { bundlePathFor, packageMacApp } from "./mac-bundle.js";
import type { AppConfig } from "./config.js";
import { compileIr, link, mergeProfileData, realRunner, ToolchainError } from "./toolchain.js";
import { parseEntry } from "./frontend.js";
import { ensureRuntimeObjects, type RuntimeObjects } from "./runtime-objects.js";
import { ensureAppArtifacts } from "./app-artifacts.js";
import { buildCacheKey } from "./build-key.js";
import { collectUsage } from "./usage.js";
import { resolveLinkFeatures, type ResolvedLinkFeature } from "./link-features.js";
import { isPrebuiltArchivePath, firstFailureLine, looksLikePrebuiltLinkFailure } from "./prebuilt.js";
import { runtimeLibDirs as defaultRuntimeLibDirs } from "./runtime-lib.js";
import type { BuildOptions, BuildResult, EmitKind, PhaseTiming } from "./options.js";
import { COMPILER_VERSION } from "./version.js";

export { COMPILER_VERSION } from "./version.js";
export { compileString, compileEntry, parseEntry, type FrontendOptions, type ParsedEntry } from "./frontend.js";
export { RUNTIME_SOURCES, type RuntimeObjects } from "./runtime-objects.js";
export type { BuildOptions, BuildResult, CompileStringResult, EmitKind, PhaseTiming } from "./options.js";

/**
 * Where the incremental cache lives when the caller does not name a directory:
 * `xbintsc_CACHE_DIR` when set, otherwise `<cwd>/.xbintsc`. The override keeps
 * an instrumented build (see `scripts/coverage-runtime.ts`) from reusing the
 * un-instrumented objects in a normal cache, which would silently yield no
 * profile data.
 */
function defaultCacheDir(): string {
  return process.env.xbintsc_CACHE_DIR || join(process.cwd(), ".xbintsc");
}

/**
 * Whether a build may link a prebuilt `runtime/lib` archive. The explicit option
 * wins; otherwise `xbintsc_PREFER_PREBUILT` decides (`0`/`false` disables) and
 * the default is to use an archive when one exists. Instrumented builds set it
 * to `0` so the C runtime is compiled (and therefore instrumented) from source.
 */
export function resolvePreferPrebuilt(explicit: boolean | undefined): boolean {
  if (explicit !== undefined) return explicit;
  const raw = process.env.xbintsc_PREFER_PREBUILT;
  if (raw === undefined || raw === "") return true;
  return raw !== "0" && raw.toLowerCase() !== "false";
}

function executableName(entry: string, outDir: string, explicit: string | undefined): string {
  if (explicit) return resolve(explicit);
  const base = basename(entry, extname(entry));
  const suffix = process.platform === "win32" ? ".exe" : "";
  return resolve(outDir, base + suffix);
}

/**
 * Explain a retry that still fails while prebuilt `gui`/`media` archives are in
 * the link. Unlike `core`/`ext_node`, those bundle SDL3/FFmpeg/glslang and
 * their sources are not part of the npm package, so the source fallback cannot
 * replace them; only a release/toolchain match can.
 */
function prebuiltFallbackError(
  error: unknown,
  runtimeObjects: RuntimeObjects,
  dirs: readonly string[] | undefined,
): unknown {
  if (!(error instanceof ToolchainError) || !looksLikePrebuiltLinkFailure(error.stderr)) return error;
  const runtimeDirs = dirs ?? defaultRuntimeLibDirs();
  const fixed = [...runtimeObjects.featureObjects, ...runtimeObjects.nativeObjects].filter((object) =>
    isPrebuiltArchivePath(object, runtimeDirs),
  );
  if (fixed.length === 0) return error;
  const archives = [...new Set(fixed.map((object) => basename(object)))].join(", ");
  return new ToolchainError(
    error.command,
    error.status,
    `${error.stderr}\n` +
      `The remaining prebuilt archives (${archives}) come from the @xbintsc/${platformSlug()} ` +
      "package. Unlike the C runtime, they bundle SDL3/FFmpeg, whose sources are not shipped " +
      "in the npm package, so they cannot be rebuilt here.\n" +
      "Build with the Xcode Command Line Tools / Visual Studio C++ toolset the release was built " +
      "with, or use a release archive built for this machine.",
  );
}

export function build(entryPath: string, options: BuildOptions = {}): BuildResult {
  const runner = options.runner ?? realRunner;
  const registry = options.extensions ?? createDefaultRegistry();
  registry.validate();
  const outDir = resolve(options.outDir ?? join(process.cwd(), "build"));
  const cacheDir = resolve(options.cacheDir ?? defaultCacheDir());
  const emit: EmitKind = options.emit ?? "exe";
  const optimize = options.optimize ?? "2";
  const lto = options.lto === true;
  const pgo = options.pgo;
  const pgoDir = resolve(options.pgoDir ?? join(outDir, "pgo"));
  if (pgo) mkdirSync(pgoDir, { recursive: true });

  const absoluteEntry = resolve(entryPath);
  const buildStarted = Date.now();
  const timings: PhaseTiming[] = [];

  const baseName = basename(absoluteEntry, extname(absoluteEntry));
  const outputPath =
    emit === "ir"
      ? resolve(options.output ?? join(outDir, baseName + ".ll"))
      : emit === "obj"
        ? resolve(options.output ?? join(outDir, baseName + ".o"))
        : executableName(absoluteEntry, outDir, options.output);

  // -- front end -----------------------------------------------------------
  const diagnostics = new DiagnosticBag();
  const parsed = parseEntry(absoluteEntry, registry, diagnostics, options.moduleOverrides);
  timings.push({ phase: "frontend", ms: Date.now() - buildStarted });

  /* Parse (or module-graph) errors leave missing nodes in the tree. Stop before
   * code generation instead of letting the binder crash on them. */
  if (diagnostics.hasErrors) {
    return { outputPath, cached: false, diagnostics: diagnostics.diagnostics, timings };
  }

  /* Optional link features are selected from the bundled program before the
   * cache key: they change which registration objects and archives link. Only
   * a linked `exe` has features; `emit obj`/`ir` produce toolchain input that
   * the caller may link itself. */
  const app: AppConfig = options.app ?? {};
  const iconPath = options.icon ?? app.icon;
  /* An app icon is decoded through the image pipeline, so force `images` even
   * when the bundled HTML has no `<img>` — but only when the enabled extensions
   * actually declare that feature (a non-GUI program may still embed an icon). */
  const hasImagesFeature = registry.linkFeatures().some((entry) => entry.feature.name === "images");
  const featureRequest = {
    features: [
      ...(options.features ?? []),
      ...(iconPath !== undefined && hasImagesFeature ? ["images"] : []),
    ],
    noFeatures: options.noFeatures,
  };
  const linkFeatures: readonly ResolvedLinkFeature[] =
    emit === "exe"
      ? resolveLinkFeatures(registry, collectUsage(parsed.sourceFile), featureRequest, diagnostics)
      : [];
  if (diagnostics.hasErrors) {
    return { outputPath, cached: false, diagnostics: diagnostics.diagnostics, timings };
  }
  if (options.verbose) {
    const names = linkFeatures.map((feature) => feature.name);
    process.stderr.write(`xbintsc: link features: ${names.length > 0 ? names.join(", ") : "none"}\n`);
  }

  let icon: IconInfo | undefined;
  if (iconPath) {
    try {
      icon = readIcon(iconPath);
    } catch (error) {
      if (error instanceof IconError) {
        diagnostics.error(DiagnosticCode.IOError, error.message);
        return { outputPath, cached: false, diagnostics: diagnostics.diagnostics };
      }
      throw error;
    }
  }

  const storage = resolveStorage(options.storage);

  const runtimeDir = findRuntimeDir();
  /* The toolchain is part of the cache key, so it has to be resolved before
   * the freshness check. `emit: "ir"` is front-end only and must keep working
   * without clang, so it is the one build that does not resolve one. */
  const toolchain: Pick<ResolvedToolchain, "clang" | "version" | "linkerArgs" | "env" | "sdkRoot"> | undefined =
    emit === "ir"
      ? undefined
      : options.clang
        ? { clang: options.clang, linkerArgs: [], env: {} }
        : resolveToolchain(runner);
  const clangVersion = toolchain?.version
    ? `${toolchain.version.major}.${toolchain.version.minor}.${toolchain.version.patch}`
    : undefined;
  const cacheKey = buildCacheKey({
    sourceText: parsed.cacheText,
    emit,
    optimize,
    arch: process.arch,
    registry,
    runtimeDir,
    cacheDir,
    icon,
    app,
    storage,
    debug: options.debug === true,
    lto,
    check: options.check !== false,
    pgo,
    pgoDir,
    features: linkFeatures.map((feature) => feature.name),
    ...(toolchain === undefined
      ? {}
      : {
          toolchain: {
            clang: toolchain.clang,
            ...(clangVersion === undefined ? {} : { version: clangVersion }),
            ...(toolchain.sdkRoot === undefined ? {} : { sdkRoot: toolchain.sdkRoot }),
            linkerArgs: toolchain.linkerArgs,
          },
        }),
  });

  // A `.app` bundle is deterministic from the output path and name, so it can be
  // part of the cache key before the bundle actually exists.
  const bundle =
    process.platform === "darwin" && emit === "exe" && app.bundle === true
      ? bundlePathFor(outputPath, app.name ?? baseName)
      : undefined;
  const cache = new BuildCache(cacheDir);
  const outputs = bundle ? [outputPath, bundle] : [outputPath];
  /* PGO profile data can change without the cache key changing, so always
   * rebuild a `--pgo-use` binary; it is an explicit optimization step. */
  if (!options.force && pgo !== "use" && !diagnostics.hasErrors && cache.isFresh(cacheKey, outputs)) {
    return {
      outputPath,
      cached: true,
      diagnostics: [],
      timings,
      features: linkFeatures.map((feature) => feature.name),
      ...(bundle ? { bundlePath: bundle } : {}),
    };
  }

  const codegenStarted = Date.now();
  const { ir } = generate(parsed.sourceFile, diagnostics, {
    builtins: registry.builtins(),
    globalValues: registry.globalValues(),
    modules: registry.modules(),
    moduleHints: registry.moduleHints(),
    globalHints: registry.globalHints(),
    compilerVersion: COMPILER_VERSION,
    debug: options.debug === true,
    check: options.check !== false,
  });
  timings.push({ phase: "codegen", ms: Date.now() - codegenStarted });

  if (options.verbose) {
    process.stderr.write(`xbintsc: generated ${ir.length} bytes of LLVM IR\n`);
  }

  if (diagnostics.hasErrors) {
    return { outputPath, cached: false, diagnostics: diagnostics.diagnostics, ir, timings };
  }

  mkdirSync(outDir, { recursive: true });
  /* An explicit `-o path/to/app.exe` (or `output` in the config) may name a
   * directory that does not exist yet: the IR and object files land in `outDir`,
   * but clang writes the *executable* to `outputPath`, and a missing parent
   * directory there makes the link fail with `LNK1104: cannot open file`. */
  mkdirSync(dirname(outputPath), { recursive: true });
  /* `emit: "ir"` writes the only requested artifact. For object/executable
   * builds the IR is an intermediate that stays in `outDir`. */
  const irPath =
    emit === "ir" ? outputPath : resolve(outDir, basename(absoluteEntry, extname(absoluteEntry)) + ".ll");
  writeFileSync(irPath, ir);

  if (emit === "ir") {
    cache.record(cacheKey, outputs);
    cache.save();
    return { outputPath, irPath, cached: false, diagnostics: [], ir, timings };
  }

  // -- toolchain -----------------------------------------------------------
  if (toolchain === undefined) {
    throw new Error("xbintsc: internal error: no toolchain resolved for a linked build");
  }
  const clangStarted = Date.now();
  const clang = toolchain.clang;
  if (pgo === "use") {
    try {
      mergeProfileData(runner, pgoDir, clang, toolchain.env);
    } catch (error) {
      if (error instanceof ToolchainError) {
        diagnostics.error(DiagnosticCode.ToolchainError, error.message);
        return { outputPath, irPath, cached: false, diagnostics: diagnostics.diagnostics, ir };
      }
      throw error;
    }
  }
  mkdirSync(cacheDir, { recursive: true });

  const objectPath = emit === "obj" ? outputPath : resolve(outDir, baseName + ".o");
  compileIr(runner, {
    clang,
    irPath,
    objectPath,
    optimize,
    env: toolchain.env,
    sdkRoot: toolchain.sdkRoot,
    debug: options.debug === true,
    lto,
    ...(pgo ? { pgo, pgoDir } : {}),
  });
  timings.push({ phase: "clang", ms: Date.now() - clangStarted });

  if (emit === "obj") {
    cache.record(cacheKey, outputs);
    cache.save();
    return { outputPath, irPath, cached: false, diagnostics: [], ir, timings };
  }

  /* The runtime is assembled before the app artifacts so a failed prebuilt
   * link can be retried with the same artifact inputs. */
  const runtimeLibDirs = options.runtimeLibDirs;
  const preferPrebuilt = resolvePreferPrebuilt(options.preferPrebuilt) && !lto && pgo === undefined;
  const assembleRuntime = (usePrebuilt: boolean): RuntimeObjects => {
    const started = Date.now();
    const assembled = ensureRuntimeObjects({
      runner,
      clang,
      ...(clangVersion === undefined ? {} : { clangVersion }),
      runtimeDir,
      cacheDir,
      registry,
      preferPrebuilt: usePrebuilt,
      env: toolchain.env,
      sdkRoot: toolchain.sdkRoot,
      lto,
      pgo,
      pgoDir,
      features: linkFeatures,
      ...(runtimeLibDirs !== undefined ? { runtimeLibDirs } : {}),
    });
    timings.push({ phase: "runtime", ms: Date.now() - started });
    return assembled;
  };

  let assembled = assembleRuntime(preferPrebuilt);

  const artifacts = ensureAppArtifacts({
    runner,
    clang,
    cacheDir,
    registry,
    app,
    icon,
    env: toolchain.env,
    sdkRoot: toolchain.sdkRoot,
    verbose: options.verbose,
  });
  if (artifacts.iconError !== undefined) {
    diagnostics.error(DiagnosticCode.ToolchainError, artifacts.iconError);
    return { outputPath, irPath, cached: false, diagnostics: diagnostics.diagnostics, ir };
  }

  /* The storage extension reads its backend/path from an embedded object, the
   * same way the GUI reads the icon. Only linked when the storage link feature
   * is active (the program actually reaches a storage global). */
  const storageObjects: string[] = [];
  if (linkFeatures.some((feature) => feature.name === "storage")) {
    storageObjects.push(ensureStorageObject(runner, clang, cacheDir, storage, toolchain.env, toolchain.sdkRoot));
  }

  const linkAssembled = (runtimeObjects: RuntimeObjects): string => {
    const started = Date.now();
    const result = link(runner, {
      clang,
      objectPaths: [
        objectPath,
        /* Feature archives come after their bridges (which reference the
         * implementation) and before the extensions' own archives (`gui.a`
         * provides symbols the bridges call back into). `Set` keeps that order
         * and drops an archive two features or an extension share. */
        ...new Set([
          ...runtimeObjects.runtimeObjects,
          ...runtimeObjects.extensionObjects,
          ...runtimeObjects.featureObjects,
          ...runtimeObjects.nativeObjects,
          ...(artifacts.entryObject !== undefined ? [artifacts.entryObject] : []),
          ...artifacts.iconObjects,
          ...storageObjects,
        ]),
      ],
      outputPath,
      linkerFlags: [
        ...toolchain.linkerArgs,
        ...(process.platform === "win32" ? ["-lws2_32", "-lbcrypt"] : ["-lm", "-pthread"]),
        ...registry.linkerFlags(),
        ...linkFeatures.flatMap((feature) => feature.linkerFlags),
        /* A GUI program is a Windows-subsystem executable: no console window is
         * created when it is launched. Console output (stdout/stderr) is lost in
         * that subsystem, so a program that wants to report things opts back in
         * with `app.console: true`. */
        ...artifacts.linkerFlags,
      ],
      optimize,
      env: toolchain.env,
      sdkRoot: toolchain.sdkRoot,
      lto,
      ...(pgo ? { pgo, pgoDir } : {}),
    });
    timings.push({ phase: "link", ms: Date.now() - started });
    return result.stderr;
  };

  /**
   * Retry once with the C runtime compiled from the sources shipped in the
   * package. The failed attempt is not cached: a later toolchain upgrade can
   * use the archive again.
   */
  const retryFromSource = (stderr: string): void => {
    const reason = firstFailureLine(stderr);
    process.stderr.write(
      "xbintsc: the prebuilt runtime archive does not match this toolchain" +
        (reason ? ` (${reason})` : "") +
        "; compiling the C runtime from source\n",
    );
    assembled = assembleRuntime(false);
    try {
      linkAssembled(assembled);
    } catch (retryError) {
      throw prebuiltFallbackError(retryError, assembled, runtimeLibDirs);
    }
  };
  const prebuiltInUse = (): boolean =>
    preferPrebuilt && assembled.prebuiltArchives.length > 0;
  /** Whether the linker talked about an archive the source fallback can replace. */
  const mentionsRebuildableArchive = (stderr: string): boolean =>
    assembled.prebuiltArchives.some((archive) => stderr.includes(basename(archive)));

  /* One attempt, captured instead of thrown so the retry below is not itself
   * caught by this decision block. `failed` is explicit because a thrown
   * `undefined` must not look like a successful link. */
  let failed = false;
  let firstError: unknown;
  let firstStderr = "";
  try {
    firstStderr = linkAssembled(assembled);
  } catch (error) {
    failed = true;
    firstError = error;
  }

  if (failed) {
    const error = firstError;
    /* The release runner's Xcode/SDK or Visual Studio toolset can be newer
     * than this machine's, and then the prebuilt archive cannot be linked
     * (`LNK2038`, `LNK2019`, `Undefined symbols`, ...). The C runtime sources
     * ship with the package, so retry once with them instead of failing on a
     * linker message the user cannot act on. */
    if (!prebuiltInUse() || !(error instanceof ToolchainError) || !looksLikePrebuiltLinkFailure(error.stderr)) {
      throw error;
    }
    retryFromSource(error.stderr);
  } else if (
    prebuiltInUse() &&
    mentionsRebuildableArchive(firstStderr) &&
    looksLikePrebuiltLinkFailure(firstStderr)
  ) {
    /* A successful link can still warn that the archive was built for a newer
     * macOS than the one being targeted: the binary would then claim the local
     * deployment target while calling newer SDK symbols at run time, so rebuild
     * it from source just like an outright failure. Only `core`/`ext_node` can
     * be replaced this way; a warning about `gui.a`/`media.a` is left alone. */
    retryFromSource(firstStderr);
  }

  const bundlePath =
    bundle !== undefined
      ? packageMacApp({
          executablePath: outputPath,
          name: app.name ?? baseName,
          bundleId: app.bundleId ?? defaultBundleId(baseName),
          ...(icon ? { icon } : {}),
          runner,
          env: toolchain.env,
        })
      : undefined;

  cache.record(cacheKey, outputs);
  cache.save();
  return {
    outputPath,
    irPath,
    cached: false,
    diagnostics: [],
    ir,
    timings,
    features: linkFeatures.map((feature) => feature.name),
    ...(bundlePath ? { bundlePath } : {}),
  };
}

/** Default `CFBundleIdentifier` for a bundle when none is configured. */
function defaultBundleId(name: string): string {
  const sanitized = name.replace(/[^A-Za-z0-9.-]/g, "");
  return `com.xbintsc.${sanitized || "app"}`;
}
