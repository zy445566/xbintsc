/**
 * Pluggable compile modules ("extensions").
 *
 * An extension teaches xbintsc about a host platform: additional C runtime
 * sources to link, libraries to pass to the linker, global functions that
 * resolve to runtime symbols, and modules that can be pulled in with `import`.
 * Node's `fs`, Bun's `Bun.file`, ... all fit this shape, so the core compiler
 * never has to grow platform specific branches.
 *
 * The default registry ships an empty baseline; callers register the
 * extensions they need before invoking the driver.
 */

import type { LinkFeature } from "./link-feature.js";
import { storageGlobals, storageLinkFeatures } from "./storage.js";
import { tlsFeature } from "./tls.js";
import { unicodeFeature } from "./unicode.js";
import { wasmFeature } from "./wasm.js";
import { loadWasmAsset } from "./wasm-asset.js";

export interface BuiltinFunction {
  /** Exported C symbol, called as `xt_value symbol(int32_t argc, xt_value *argv)`. */
  readonly symbol: string;
  readonly returnVoid?: boolean;
}

/**
 * A global *value* rather than a function: the name resolves to whatever a
 * runtime getter returns, so `window`, `document` or a host constructor
 * (`new AudioContext()`) can be reached without declaring them in the source.
 *
 * `symbol` has the usual `(int32_t argc, xt_value *argv)` ABI and is called
 * with no arguments, or with one argument when `argument` is set (that is how
 * a host hands a single getter a type name such as `"HTMLCanvasElement"`).
 * `new Name(...)` lowers to the getter followed by an ordinary `xt_new`, so a
 * host constructor is just a global value that returns a function.
 */
export interface GlobalValue {
  readonly symbol: string;
  /** Passed as the only argument; omit to call the getter with none. */
  readonly argument?: string;
  /**
   * Read (and call) this global as a *member of the object `symbol` returns*
   * instead of as the getter's own result.
   *
   * Browsers put `innerWidth`, `location` or `addEventListener` in the global
   * scope because the global object *is* the window; xbintsc's globals are
   * compiler-provided names with no global object behind them. Declaring
   * `{ symbol: "xt_browser_window", member: "innerWidth" }` gives the name the
   * browser semantics with the host object the extension already exposes: a
   * read lowers to `xt_get(window, "innerWidth")` (getters run with the window
   * as `this`, so the value is live rather than snapshotted at startup) and a
   * call lowers to `xt_call_method(window, "addEventListener", …)`.
   */
  readonly member?: string;
}

/**
 * One binding a Node-style module exports. It is either a direct runtime
 * function with the uniform `(argc, argv)` ABI (`symbol`), or a named method
 * dispatched through a namespace table (`namespace` + `method`), e.g.
 * `path.join` -> `xt_path_static("join", ...)`.
 */
export interface ModuleExport {
  readonly symbol?: string;
  readonly returnVoid?: boolean;
  readonly namespace?: string;
  readonly method?: string;
  /**
   * Runtime getter used when the binding is read as a *value* rather than
   * called (e.g. `import { isMainThread } from "worker_threads"`). The symbol
   * has the uniform `(i32, i64*)` ABI and is invoked with no arguments.
   */
  readonly valueSymbol?: string;
  /**
   * Marks a runtime symbol as a constructor callable with `new` (it has the
   * `(i32, i64*)` signature). Lets `import { EventEmitter } from "events"` be
   * used as `new EventEmitter()`.
   */
  readonly isConstructor?: boolean;
  /**
   * Runtime getter `(i32, i64*)` returning the prototype object a constructor
   * *value* carries, so `class X extends EventEmitter` chains onto
   * `EventEmitter.prototype` instead of a fresh plain object. Only meaningful
   * together with `isConstructor`.
   */
  readonly prototypeSymbol?: string;
}

export type ModuleExports = Readonly<Record<string, ModuleExport>>;

/** A module an extension makes importable (e.g. `import { x } from "fs"`). */
export interface ExtensionModule {
  /** Named exports for `import { x } from "..."`. */
  readonly exports?: ModuleExports;
  /** Namespace name for `import * as ns` / `import ns from`, e.g. `path`. */
  readonly namespace?: string;
}

/** The result of an extension asset loader rewriting one imported file. */
export interface AssetLoadResult {
  /**
   * The TypeScript source the bundler parses in place of the raw file. It may
   * contain its own `import`/`export` statements, which are followed normally.
   */
  readonly moduleSource: string;
  /**
   * Ranges of `moduleSource` that were copied verbatim from *another* file —
   * for instance the body of `<script src="app.js">` wrapped by the `gui`
   * `.html` loader. Nodes inside a range keep that file as their origin, so
   * diagnostics name the file the user actually wrote and the checker's
   * plain-JavaScript exemption still applies to a `.js` script.
   */
  readonly sourceRanges?: readonly AssetSourceRange[];
  /**
   * Extra files the transformed module depends on that are *not* reached
   * through imports (for cache invalidation). Imported files are already
   * tracked by the bundler.
   */
  readonly dependencies?: readonly string[];
}

/** A `[start, end)` span of a generated module copied from `file`. */
export interface AssetSourceRange {
  readonly start: number;
  readonly end: number;
  readonly file: string;
  /**
   * The copied source is plain JavaScript even though `file` is not a `.js`
   * file (an inline `<script>` body in an HTML page). Nodes inside the span
   * then skip the type checker, exactly like an external `.js` script.
   */
  readonly untyped?: boolean;
}

/** Rewrites an imported file (selected by extension) into a TS module. */
export type AssetLoader = {
  (path: string, source: string): AssetLoadResult;
  /**
   * The loader consumes raw bytes rather than UTF-8 text. The bundler then
   * decodes the file as a byte string (Latin-1) so every byte survives the
   * `source` parameter; a `.wasm` loader uses this to embed a binary module.
   */
  readonly binary?: boolean;
};

export interface Extension {
  readonly name: string;
  /** Description shown by `xbintsc ext list`. */
  readonly description?: string;
  /**
   * Other extensions this one needs. The registry rejects a build that enables
   * it without them, so a dependent extension fails with an actionable message
   * instead of an unresolved symbol at link time.
   */
  readonly requires?: readonly string[];
  /** C/asm sources compiled and linked alongside the generated module. */
  runtimeSources?(): readonly string[];
  /**
   * Pre-built object files or static archives linked alongside the generated
   * module. This is the hook for native extensions written in C++ or Rust:
   * compile them to `extern "C"` objects (or a static library) that use the
   * `xt_value` ABI, then hand the artifacts to the driver through an
   * `Extension` such as the one built by `src/extensions/native.ts`.
   *
   * The paths must already exist; the driver passes them straight to the
   * linker and never recompiles them.
   */
  nativeObjects?(): readonly string[];
  /** Extra linker flags (e.g. `["-lm"]`, `["-framework", "CoreFoundation"]`). */
  linkerFlags?(): readonly string[];
  /** Global identifiers that resolve to runtime symbols when called. */
  builtins?(): Readonly<Record<string, BuiltinFunction>>;
  /**
   * Global identifiers that resolve to a runtime *value* (`window`,
   * `document`, a host constructor). They need no declaration in the source
   * and are not callable-by-name: reading the identifier calls the getter.
   */
  globalValues?(): Readonly<Record<string, GlobalValue>>;
  /**
   * Global identifiers this extension *would* provide when enabled. Only used
   * for diagnostics: when the extension is registered these names come from
   * `builtins` / `globalValues`; when it is merely hinted the compiler turns a
   * use of one into "pass --ext <name>" instead of an unresolved symbol at
   * link time (`process` / `Buffer` without the node extension).
   */
  globalNames?(): readonly string[];
  /** Modules importable as `import ... from "<specifier>"`. */
  modules?(): Readonly<Record<string, ExtensionModule>>;
  /**
   * Rewrite imported assets into TS modules, keyed by file extension
   * (including the dot, e.g. `".html"`). The bundler consults these right
   * after reading a file and before parsing it, so the core compiler never
   * learns about any particular asset format.
   */
  assetLoaders?(): Readonly<Record<string, AssetLoader>>;
  /**
   * Optional heavy capabilities this extension can contribute only when a
   * program may use them (`media`, `gpu`, `images`, `shaping`, `webgl`, …). The driver selects among them
   * from the bundled source and links their registration source and archives
   * only when active; see {@link LinkFeature}.
   */
  linkFeatures?(): readonly LinkFeature[];
}

/** A link feature together with the extension that declared it. */
export interface LinkFeatureDeclaration {
  readonly feature: LinkFeature;
  readonly extension: string;
}

/**
 * A lookup table keyed by names the program writes. A plain object literal
 * inherits `Object.prototype`, so `table["toString"]` would answer with
 * `Object.prototype.toString` and the generator would emit that function's text
 * as an LLVM symbol.
 */
function lookupTable<T>(): Record<string, T> {
  return Object.create(null) as Record<string, T>;
}

export class ExtensionRegistry {
  private readonly extensions = new Map<string, Extension>();
  /**
   * Module specifier -> extension name for extensions that are known to the
   * caller but not registered. Lets the compiler turn a missing `import`
   * (`import { createServer } from "node:http"`) into an actionable hint
   * (`pass --ext node`) instead of a confusing downstream error.
   */
  private readonly hints = new Map<string, string>();
  /** Global identifier -> extension name for hinted (unregistered) extensions. */
  private readonly globalNameHints = new Map<string, string>();

  register(extension: Extension): this {
    if (this.extensions.has(extension.name)) {
      throw new Error(`Extension '${extension.name}' is already registered`);
    }
    this.extensions.set(extension.name, extension);
    return this;
  }

  /**
   * Record every module an extension would provide if it were registered. The
   * extension itself is *not* enabled: this only feeds diagnostics, so a user
   * who forgot `--ext node` is told which flag to pass.
   */
  hintExtension(extension: Extension): this {
    for (const specifier of Object.keys(extension.modules?.() ?? {})) {
      this.hints.set(specifier, extension.name);
    }
    for (const name of extension.globalNames?.() ?? []) {
      this.globalNameHints.set(name, extension.name);
    }
    return this;
  }

  /** Module specifier -> extension name hints for unregistered extensions. */
  moduleHints(): Readonly<Record<string, string>> {
    const hints: Record<string, string> = {};
    for (const [specifier, name] of this.hints) {
      if (!this.extensions.has(name)) hints[specifier] = name;
    }
    return hints;
  }

  /**
   * Global identifiers provided by an enabled extension. A name that is both
   * hinted by a disabled extension and provided by an enabled one (gui and
   * webworker both define `self`) must stay accepted.
   */
  private enabledGlobalNames(): Set<string> {
    const names = new Set<string>();
    for (const extension of this.extensions.values()) {
      for (const name of Object.keys(extension.globalValues?.() ?? {})) names.add(name);
      for (const name of Object.keys(extension.builtins?.() ?? {})) names.add(name);
      for (const name of extension.globalNames?.() ?? []) names.add(name);
    }
    return names;
  }

  /** Global identifier -> extension name hints for unregistered extensions. */
  globalHints(): Readonly<Record<string, string>> {
    const hints: Record<string, string> = lookupTable<string>();
    const provided = this.enabledGlobalNames();
    for (const [name, extension] of this.globalNameHints) {
      if (!this.extensions.has(extension) && !provided.has(name)) hints[name] = extension;
    }
    return hints;
  }

  unregister(name: string): boolean {
    return this.extensions.delete(name);
  }

  /**
   * Throw when a registered extension requires one that is not registered, or
   * when two extensions declare the same link feature.
   * Called before a build so a missing dependency reports which flags to pass
   * instead of failing later with an unresolved symbol.
   */
  validate(): this {
    const features = new Map<string, string>();
    for (const extension of this.extensions.values()) {
      for (const dependency of extension.requires ?? []) {
        if (this.extensions.has(dependency)) continue;
        throw new Error(
          `extension '${extension.name}' requires the '${dependency}' extension; ` +
            `pass --ext ${dependency},${extension.name}`,
        );
      }
      for (const feature of extension.linkFeatures?.() ?? []) {
        const owner = features.get(feature.name);
        if (owner !== undefined && owner !== extension.name) {
          throw new Error(
            `link feature '${feature.name}' is declared by both '${owner}' and '${extension.name}'`,
          );
        }
        features.set(feature.name, extension.name);
      }
    }
    return this;
  }

  get(name: string): Extension | undefined {
    return this.extensions.get(name);
  }

  has(name: string): boolean {
    return this.extensions.has(name);
  }

  all(): readonly Extension[] {
    return [...this.extensions.values()];
  }

  /** Flatten every registered builtin into one lookup table. */
  builtins(): Readonly<Record<string, BuiltinFunction>> {
    const merged = lookupTable<BuiltinFunction>();
    for (const extension of this.extensions.values()) {
      const builtins = extension.builtins?.();
      if (builtins) Object.assign(merged, builtins);
    }
    return merged;
  }

  /** Flatten every registered extension's global values into one lookup. */
  globalValues(): Readonly<Record<string, GlobalValue>> {
    const merged = lookupTable<GlobalValue>();
    for (const extension of this.extensions.values()) {
      const values = extension.globalValues?.();
      if (values) Object.assign(merged, values);
    }
    return merged;
  }

  /** Flatten every registered extension's importable modules. */
  modules(): Readonly<Record<string, ExtensionModule>> {
    const merged = lookupTable<ExtensionModule>();
    for (const extension of this.extensions.values()) {
      const modules = extension.modules?.();
      if (!modules) continue;
      for (const [specifier, module] of Object.entries(modules)) {
        const existing = merged[specifier];
        merged[specifier] = {
          namespace: module.namespace ?? existing?.namespace,
          exports: { ...existing?.exports, ...module.exports },
        };
      }
    }
    return merged;
  }

  /**
   * Flatten every registered extension's asset loaders, keyed by file
   * extension. A later extension overrides an earlier one for the same
   * extension (mirroring `modules()`).
   */
  assetLoaders(): Readonly<Record<string, AssetLoader>> {
    const merged = lookupTable<AssetLoader>();
    for (const extension of this.extensions.values()) {
      const loaders = extension.assetLoaders?.();
      if (loaders) Object.assign(merged, loaders);
    }
    return merged;
  }

  /**
   * Every optional link feature declared by the registered extensions, paired
   * with its provider. Features of extensions that are not enabled are absent,
   * so a program cannot accidentally link `media` through `node`.
   */
  linkFeatures(): readonly LinkFeatureDeclaration[] {
    const declarations: LinkFeatureDeclaration[] = [];
    for (const extension of this.extensions.values()) {
      for (const feature of extension.linkFeatures?.() ?? []) {
        declarations.push({ feature, extension: extension.name });
      }
    }
    return declarations;
  }

  runtimeSources(): readonly string[] {
    const sources: string[] = [];
    for (const extension of this.extensions.values()) {
      const extra = extension.runtimeSources?.();
      if (extra) sources.push(...extra);
    }
    return sources;
  }

  /** Flatten every registered extension's pre-built native objects. */
  nativeObjects(): readonly string[] {
    const objects: string[] = [];
    for (const extension of this.extensions.values()) {
      const extra = extension.nativeObjects?.();
      if (extra) objects.push(...extra);
    }
    return objects;
  }

  linkerFlags(): readonly string[] {
    const flags: string[] = [];
    for (const extension of this.extensions.values()) {
      const extra = extension.linkerFlags?.();
      if (extra) flags.push(...extra);
    }
    return flags;
  }
}

/**
 * A built-in extension that exposes the runtime's own console/IO helpers. It is
 * always present so `console.log` works even without a platform extension, and
 * it also contributes the SQLite-backed Web Storage/IndexedDB globals as a link
 * feature (see `./storage.js`) so `localStorage`/`sessionStorage`/`indexedDB`
 * are always reachable while SQLite is linked only when used.
 */
export const coreExtension: Extension = {
  name: "core",
  description: "Core runtime helpers (console, print, Web Storage and IndexedDB)",
  builtins: () => ({
    print: { symbol: "xt_println" },
  }),
  globalValues: () => storageGlobals,
  linkFeatures: () => [...storageLinkFeatures, tlsFeature, wasmFeature, unicodeFeature],
  assetLoaders: () => ({ ".wasm": loadWasmAsset }),
};

export function createDefaultRegistry(): ExtensionRegistry {
  return new ExtensionRegistry().register(coreExtension);
}
