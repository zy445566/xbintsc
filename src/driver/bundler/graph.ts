/**
 * Import-graph loading: parse and bind the entry module and every module it
 * reaches, in dependency order.
 */

import { existsSync, readFileSync } from "node:fs";
import { dirname, extname } from "node:path";
import { SyntaxKind, type ExportDeclaration, type ImportAttribute, type ImportDeclaration, type NamedExports, type SourceFileNode, type Statement } from "../../ast/nodes.js";
import { bind, type BindResult } from "../../binder/binder.js";
import { DiagnosticBag, DiagnosticCode } from "../../diagnostics/diagnostic.js";
import { SourceFile } from "../../diagnostics/source.js";
import { sourceTextFromBytes } from "../../diagnostics/source-text.js";
import { Parser } from "../../parser/parser.js";
import type { AssetLoader } from "../../extensions/registry.js";
import {
  inferredAssetKind,
  isImportAssetKind,
  moduleShape,
  probeSuffixes,
  typeAttribute,
  typedModuleSource,
  type ImportAssetKind,
  type ImportModuleShape,
} from "./import-attributes.js";
import { classifyDependency } from "./resolve.js";
import { collectRequireSites, isNodeModulesPath, usesCommonJS } from "./commonjs.js";
import { collectDynamicImportSites } from "./dynamic-import.js";
import type { EntryProbe, ModuleRecord, OriginRange } from "./types.js";

/** One import/re-export edge: its specifier plus any `with` attributes. */
interface ModuleEdge {
  readonly specifier: string;
  readonly attributes: readonly ImportAttribute[];
}

/**
 * True when an import has no runtime binding, so it is not a module edge:
 * `import type { T } from "..."` or `import { type T } from "..."`. A
 * side-effect-only import (`import "..."`) and an empty clause
 * (`import {} from "..."`) both evaluate the module and *are* edges. Types are
 * erased, so a type-only import must not pull the target into the bundle —
 * and, in particular, must not turn the mutual `import type` references
 * between source files into a circular-import error.
 */
export function isTypeOnlyImport(declaration: ImportDeclaration): boolean {
  const clause = declaration.importClause;
  if (!clause) return false;
  if (clause.isTypeOnly) return true;
  if (clause.name) return false;
  const bindings = clause.namedBindings;
  if (!bindings) return true;
  if (bindings.kind === SyntaxKind.NamespaceImport) return false;
  // `import {} from "..."` is an empty clause but still evaluates the module.
  return bindings.elements.length > 0 && bindings.elements.every((element) => element.isTypeOnly);
}

/** True when an export declaration only re-exports types. */
export function isTypeOnlyExport(declaration: ExportDeclaration): boolean {
  if (declaration.isTypeOnly) return true;
  const clause = declaration.exportClause;
  if (!clause || clause.kind !== SyntaxKind.NamedExports) return false;
  const elements = (clause as NamedExports).elements;
  // `export {} from "..."` is a side-effect re-export, not a type-only one.
  return elements.length > 0 && elements.every((element) => element.isTypeOnly);
}

function moduleSpecifierOf(statement: Statement): ModuleEdge | undefined {
  if (statement.kind === SyntaxKind.ImportDeclaration) {
    const declaration = statement as ImportDeclaration;
    if (isTypeOnlyImport(declaration)) return undefined;
    return { specifier: declaration.moduleSpecifier.value, attributes: declaration.attributes };
  }
  if (statement.kind === SyntaxKind.ExportDeclaration) {
    const declaration = statement as ExportDeclaration;
    if (isTypeOnlyExport(declaration)) return undefined;
    const specifier = declaration.moduleSpecifier;
    if (specifier) return { specifier: specifier.value, attributes: declaration.attributes ?? [] };
  }
  return undefined;
}

/** Load, parse and bind the entry module and every module it imports. */
export function loadGraph(
  entryPath: string,
  diagnostics: DiagnosticBag,
  externalSpecifiers: ReadonlySet<string>,
  assetLoaders: Readonly<Record<string, AssetLoader>> = {},
  moduleOverrides?: Readonly<Record<string, string>>,
  entryProbe?: EntryProbe,
): ModuleRecord[] | undefined {
  const records = new Map<string, ModuleRecord>();
  const order: ModuleRecord[] = [];
  /* Modules on the current depth-first path, for cycle reporting. A module is
   * added to `records` only after its dependencies finish, so a back edge is
   * still "visiting" when it is reached. */
  const stack: string[] = [];
  /* How each loaded path is materialised, so one file cannot be imported as a
   * JSON value by one module and as text by another. */
  const shapes = new Map<string, { readonly shape: ImportModuleShape; readonly kind: ImportAssetKind }>();
  let counter = 0;
  let failed = false;

  /**
   * The declared `type` of an edge. `undefined` means "no type attribute" and
   * `null` means "unsupported type, already reported".
   */
  const declaredKindOf = (
    attributes: readonly ImportAttribute[] | undefined,
    fromPath: string,
  ): ImportAssetKind | null | undefined => {
    const attribute = typeAttribute(attributes);
    if (!attribute) return undefined;
    if (isImportAssetKind(attribute.value)) return attribute.value;
    diagnostics.error(
      DiagnosticCode.InvalidImportAttribute,
      `Unsupported import type '${attribute.value}'; supported types are 'json', 'text', 'css', 'bytes' and 'wasm'`,
      attribute,
      fromPath,
    );
    failed = true;
    return null;
  };

  /**
   * Remember the path an edge resolved to. One specifier has one resolution per
   * module; an import attribute can make the same specifier probe a different
   * file (`./data` + `type: "json"` vs `./data`), which the later bundling
   * passes cannot represent because they look the edge up by specifier.
   */
  const recordDependency = (
    record: ModuleRecord,
    specifier: string,
    resolvedPath: string,
    range: { readonly start: number; readonly end: number },
    fromPath: string,
  ): void => {
    const previous = record.dependencies.get(specifier);
    if (previous !== undefined && previous !== resolvedPath) {
      diagnostics.error(
        DiagnosticCode.InvalidImportAttribute,
        `Import '${specifier}' resolves to both '${previous}' and '${resolvedPath}'; use distinct specifiers for the two module types`,
        range,
        fromPath,
      );
      failed = true;
      return;
    }
    record.dependencies.set(specifier, resolvedPath);
  };

  const load = (
    path: string,
    kind: ImportAssetKind | undefined,
    range: { readonly start: number; readonly end: number } | undefined,
    fromPath: string | undefined,
  ): ModuleRecord | undefined => {
    if (!existsSync(path)) {
      diagnostics.error(DiagnosticCode.CodegenError, `Cannot find module '${path}'`, range, fromPath);
      failed = true;
      return undefined;
    }
    const existing = records.get(path);
    const extension = extname(path).toLowerCase();
    const effective = kind ?? inferredAssetKind(extension);
    if (effective) {
      const shape = moduleShape(effective);
      const previous = shapes.get(path);
      if (previous && previous.shape !== shape) {
        diagnostics.error(
          DiagnosticCode.InvalidImportAttribute,
          `Module '${path}' is already imported as '${previous.kind}'; it cannot also be imported as '${effective}'`,
          range,
          fromPath,
        );
        failed = true;
        return existing;
      }
      shapes.set(path, { shape, kind: effective });
    }
    if (existing) return existing;
    if (stack.includes(path)) {
      /* A back-edge closes an import cycle. The target is already being loaded
       * and will be added to `records` when its own load finishes; do not
       * recurse into it again. The merge resolves the resulting forward
       * reference through the hoisted top-level bindings. */
      return undefined;
    }
    stack.push(path);
    const loader = assetLoaders[extension];
    let text: string;
    let originRanges: readonly OriginRange[] | undefined;
    let sourceFile: SourceFileNode;
    let bindResult: BindResult;
    if (entryProbe && path === entryPath && kind === undefined && effective === undefined && !loader) {
      text = entryProbe.text;
      sourceFile = entryProbe.sourceFile;
      bindResult = entryProbe.bind;
    } else {
      /* A text asset is normalised from UTF-8; a binary asset loader (`.wasm`)
       * receives one Latin-1 code unit per byte so no byte can be replaced. */
      const fileBytes = readFileSync(path);
      if (kind) {
        /* An explicit `type` wins over an extension loader: `"./page.html"` with
         * `type: "text"` embeds the page source, not the gui HTML module. */
        const loaded = typedModuleSource(kind, path, fileBytes);
        if (loaded.source === undefined) {
          diagnostics.error(DiagnosticCode.CodegenError, loaded.error ?? `Cannot load '${path}' as '${kind}'`, range, fromPath);
          failed = true;
          stack.pop();
          return undefined;
        }
        text = loaded.source;
      } else if (loader) {
        const raw = loader.binary === true
          ? fileBytes.toString("latin1")
          : sourceTextFromBytes(fileBytes);
        try {
          const loaded = loader(path, raw);
          text = loaded.moduleSource;
          originRanges = loaded.sourceRanges;
        } catch (error) {
          diagnostics.error(
            DiagnosticCode.CodegenError,
            error instanceof Error ? error.message : String(error),
          );
          failed = true;
          stack.pop();
          return undefined;
        }
      } else if (extension === ".json") {
        // `resolveJsonModule`: a JSON file imports as a module whose default
        // export is the parsed value. JSON is a subset of expression syntax, so
        // `export default <json>;` is always valid TypeScript.
        text = `export default ${sourceTextFromBytes(fileBytes)};\n`;
      } else {
        text = sourceTextFromBytes(fileBytes);
      }
      const file = new SourceFile(path, text);
      const parser = new Parser(file, diagnostics);
      sourceFile = parser.parseSourceFile();
      bindResult = bind(sourceFile);
    }
    const record: ModuleRecord = {
      path,
      text,
      sourceFile,
      bind: bindResult,
      prefix: `m${counter++}_`,
      exports: new Map(),
      originalNames: new Map(),
      finalNames: new Map(),
      commonjs: false,
      dependencies: new Map(),
      originRanges,
    };
    // `require` / `module` / `exports` are only honoured inside `node_modules`,
    // so user code keeps its ESM-only diagnostic.
    record.commonjs = isNodeModulesPath(path) && usesCommonJS(bindResult);

    for (const statement of sourceFile.statements) {
      const edge = moduleSpecifierOf(statement);
      if (!edge) continue;
      const edgeKind = declaredKindOf(edge.attributes, path);
      if (edgeKind === null) continue;
      const dependency = classifyDependency(
        dirname(path),
        edge.specifier,
        externalSpecifiers,
        moduleOverrides,
        edgeKind ? probeSuffixes(edgeKind) : undefined,
      );
      if (dependency.kind === "external") continue;
      if (dependency.kind === "missing") {
        diagnostics.error(
          DiagnosticCode.CodegenError,
          `Cannot resolve module '${edge.specifier}' from '${path}'`,
          statement,
          path,
        );
        failed = true;
        continue;
      }
      load(dependency.path, edgeKind, statement, path);
      recordDependency(record, edge.specifier, dependency.path, statement, path);
    }

    // A dynamic `import("literal")` is a static edge too: the target must be
    // bundled so the merge can lower the import to a namespace-object factory.
    for (const site of collectDynamicImportSites(sourceFile)) {
      const siteKind = declaredKindOf(site.attributes, path);
      if (siteKind === null) continue;
      const dependency = classifyDependency(
        dirname(path),
        site.specifier,
        externalSpecifiers,
        moduleOverrides,
        siteKind ? probeSuffixes(siteKind) : undefined,
      );
      if (dependency.kind === "external") continue;
      if (dependency.kind === "missing") {
        diagnostics.error(
          DiagnosticCode.CodegenError,
          `Cannot resolve dynamic import '${site.specifier}' from '${path}'`,
          site.expression,
          path,
        );
        failed = true;
        continue;
      }
      load(dependency.path, siteKind, site.expression, path);
      recordDependency(record, site.specifier, dependency.path, site.expression, path);
    }

    // A CommonJS module's `require("...")` calls are dynamic import edges: the
    // target must be bundled (and evaluated) before this module runs.
    if (record.commonjs) {
      for (const site of collectRequireSites(sourceFile, bindResult)) {
        const dependency = classifyDependency(dirname(path), site.specifier, externalSpecifiers, moduleOverrides);
        if (dependency.kind === "file") {
          load(dependency.path, undefined, site.node, path);
          recordDependency(record, site.specifier, dependency.path, site.node, path);
        }
      }
    }
    stack.pop();
    records.set(path, record);
    order.push(record);
    return record;
  };

  load(entryPath, undefined, undefined, undefined);
  if (failed) return undefined;
  return order;
}
