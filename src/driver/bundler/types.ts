/**
 * Shared types for the source-level module bundler.
 */

import type { SourceFileNode } from "../../ast/nodes.js";
import type { BindResult } from "../../binder/binder.js";

/** A `[start, end)` span of a synthesized module that came from `file`. */
export interface OriginRange {
  readonly start: number;
  readonly end: number;
  readonly file: string;
}

export interface ModuleRecord {
  readonly path: string;
  readonly text: string;
  readonly sourceFile: SourceFileNode;
  readonly bind: BindResult;
  readonly prefix: string;
  /** exported name -> final (renamed) local name */
  readonly exports: Map<string, string>;
  /** original local name of every top-level symbol */
  readonly originalNames: Map<number, string>;
  /** final name of every top-level symbol */
  readonly finalNames: Map<number, string>;
  /**
   * True when the module is CommonJS (it references `require`, `module` or
   * `exports` as a free identifier). Its `exports` map points at synthetic
   * per-module bindings lowered by the bundler.
   */
  commonjs: boolean;
  /**
   * Import specifier → the absolute path the graph resolved it to. Resolution
   * can depend on an import attribute (`type: "json"` probes `.json` first),
   * so later bundling passes look the path up here instead of resolving the
   * specifier a second time without its attributes.
   */
  readonly dependencies: Map<string, string>;
  /** Synthetic `module` object for a CommonJS module (`<prefix>$cjs_module`). */
  cjsModule?: string;
  /**
   * Spans of a *synthesized* module text that were copied from another file
   * (an extension asset loader's `sourceRanges`). Nodes inside one keep that
   * file as their origin instead of `path`.
   */
  originRanges?: readonly OriginRange[];
}

export interface BundleResult {
  readonly sourceFile: SourceFileNode;
  readonly text: string;
  readonly moduleCount: number;
}

/** An already parsed and bound entry, reused by the graph probe. */
export interface EntryProbe {
  readonly text: string;
  readonly sourceFile: SourceFileNode;
  readonly bind: BindResult;
}

export interface PackageJson {
  readonly main?: string;
  readonly module?: string;
  readonly exports?: unknown;
  readonly imports?: unknown;
}

export type DependencyResolution =
  | { readonly kind: "external" }
  | { readonly kind: "file"; readonly path: string }
  | { readonly kind: "missing" };
