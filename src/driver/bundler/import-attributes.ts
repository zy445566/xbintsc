/**
 * Import attributes (`with { … }` / legacy `assert { … }`).
 *
 * The parser keeps an attribute clause as metadata on the import/export
 * declaration. This module gives that metadata meaning at the driver layer:
 * the `type` value selects how the imported file is loaded, the type decides
 * which file extension an extension-less specifier probes, and a non-source
 * file is turned into a module with a default export.
 *
 * Supported types (the union of the Node, HTML and bundler conventions):
 *
 *   json   the parsed JSON value            (Node / HTML)
 *   text   the file's text as a string      (bundlers)
 *   css    the stylesheet text as a string  (bundlers; see the docs)
 *   bytes  the file's bytes as a Uint8Array (bundlers)
 *   wasm   the binary as a Uint8Array       (HTML / WebAssembly)
 *
 * A type is validated, not guessed: an unknown value is a build error naming
 * the supported set. Attributes other than `type` are ignored (Node rejects
 * unknown attribute names; the compiler keeps them for other tools).
 */

import {
  SyntaxKind,
  type Expression,
  type ImportAttribute,
  type ObjectLiteralExpression,
  type ObjectLiteralElementLike,
  type PropertyName,
} from "../../ast/nodes.js";
import { sourceTextFromBytes } from "../../diagnostics/source-text.js";

export type ImportAssetKind = "json" | "text" | "css" | "bytes" | "wasm";

/** Every `type` value the compiler understands, in documentation order. */
export const IMPORT_ASSET_KINDS: readonly ImportAssetKind[] = ["json", "text", "css", "bytes", "wasm"];

const IMPORT_ASSET_KIND_SET: ReadonlySet<string> = new Set(IMPORT_ASSET_KINDS);

/**
 * Extensions probed for an extension-less specifier, per type. The declared
 * type wins over the ordinary `.ts` / `.js` probe order, so
 * `import data from "./config" with { type: "json" }` loads `config.json` even
 * when a `config.ts` sibling exists.
 */
const PROBE_SUFFIXES: Readonly<Record<ImportAssetKind, readonly string[]>> = {
  json: [".json"],
  text: [".txt", ".text", ".md", ".html", ".htm", ".css", ".svg", ".xml", ".csv", ".log"],
  css: [".css"],
  bytes: [".bin", ".dat", ".wasm"],
  wasm: [".wasm"],
};

/** File extensions an ordinary (attribute-less) import loads as an asset. */
const INFERRED_KINDS: Readonly<Record<string, ImportAssetKind>> = {
  ".json": "json",
  ".wasm": "wasm",
};

/**
 * Every extension that can be an asset module: the probed suffixes plus the
 * inferred (attribute-less) ones. `xbintsc watch` fingerprints these.
 */
export const IMPORT_ASSET_EXTENSIONS: readonly string[] = [
  ".json",
  ".txt",
  ".text",
  ".md",
  ".html",
  ".htm",
  ".css",
  ".svg",
  ".xml",
  ".csv",
  ".log",
  ".bin",
  ".dat",
  ".wasm",
];

/** The `type` attribute of a clause, or `undefined` when it has none. */
export function typeAttribute(attributes: readonly ImportAttribute[] | undefined): ImportAttribute | undefined {
  if (!attributes) return undefined;
  for (const attribute of attributes) {
    if (attribute.name === "type") return attribute;
  }
  return undefined;
}

/** Whether `value` is a `type` attribute value the compiler supports. */
export function isImportAssetKind(value: string): value is ImportAssetKind {
  return IMPORT_ASSET_KIND_SET.has(value);
}

/** Suffixes probed for an extension-less specifier of a declared type. */
export function probeSuffixes(kind: ImportAssetKind): readonly string[] {
  return PROBE_SUFFIXES[kind];
}

/** The asset kind an ordinary import of a file with `extension` has. */
export function inferredAssetKind(extension: string): ImportAssetKind | undefined {
  return INFERRED_KINDS[extension];
}

/**
 * How a module is materialised, independently of the spelling of its type.
 * `text` and `css` both produce a string, `bytes` and `wasm` both produce a
 * `Uint8Array`; importing the same file under two spellings of one shape is
 * not a conflict, importing it as a JSON value and as text is.
 */
export type ImportModuleShape = "json" | "text" | "bytes";

export function moduleShape(kind: ImportAssetKind): ImportModuleShape {
  if (kind === "json") return "json";
  if (kind === "text" || kind === "css") return "text";
  return "bytes";
}

/** Attribute list of a dynamic import's literal options object, if any. */
export function dynamicImportAttributes(options: Expression | undefined): ImportAttribute[] {
  if (!options || options.kind !== SyntaxKind.ObjectLiteralExpression) return [];
  const clause = objectProperty(options as ObjectLiteralExpression, "with");
  const declared = clause ?? objectProperty(options as ObjectLiteralExpression, "assert");
  if (!declared || declared.kind !== SyntaxKind.ObjectLiteralExpression) return [];
  const attributes: ImportAttribute[] = [];
  for (const property of (declared as ObjectLiteralExpression).properties) {
    const name = propertyName(property);
    const value = propertyStringValue(property);
    if (name === undefined || value === undefined) continue;
    attributes.push({ name, value, start: property.start, end: property.end });
  }
  return attributes;
}

function objectProperty(node: ObjectLiteralExpression, name: string): Expression | undefined {
  for (const property of node.properties) {
    if (property.kind !== SyntaxKind.PropertyAssignment) continue;
    if (propertyNameText((property as { name: PropertyName }).name) !== name) continue;
    return (property as { initializer: Expression }).initializer;
  }
  return undefined;
}

function propertyName(property: ObjectLiteralElementLike): string | undefined {
  if (property.kind !== SyntaxKind.PropertyAssignment) return undefined;
  return propertyNameText((property as { name: PropertyName }).name);
}

function propertyStringValue(property: ObjectLiteralElementLike): string | undefined {
  if (property.kind !== SyntaxKind.PropertyAssignment) return undefined;
  const initializer = (property as { initializer: Expression }).initializer;
  return initializer.kind === SyntaxKind.StringLiteral ? initializer.value : undefined;
}

function propertyNameText(name: PropertyName): string | undefined {
  switch (name.kind) {
    case SyntaxKind.Identifier:
      return name.text;
    case SyntaxKind.StringLiteral:
      return name.value;
    case SyntaxKind.NumericLiteral:
      return name.text;
    default:
      return undefined;
  }
}

/** A synthesised module, or the reason the asset could not be turned into one. */
export interface TypedModuleResult {
  readonly source?: string;
  readonly error?: string;
}

/**
 * Turn a non-source asset into a TypeScript module text. `bytes` is the raw
 * file either as a buffer (a host build) or as a byte string (a self-hosted
 * compiler), exactly what `sourceTextFromBytes` accepts.
 */
export function typedModuleSource(
  kind: ImportAssetKind,
  path: string,
  bytes: Uint8Array | string,
): TypedModuleResult {
  switch (kind) {
    case "json": {
      /* JSON is a subset of expression syntax, so the parsed text can be
       * emitted as the default export verbatim. Validate it here to report
       * the file rather than a confusing parse error inside generated code. */
      const raw = sourceTextFromBytes(bytes);
      try {
        JSON.parse(raw);
      } catch (error) {
        return { error: `Invalid JSON module '${path}': ${error instanceof Error ? error.message : String(error)}` };
      }
      return { source: `export default ${raw};\n` };
    }
    case "text":
    case "css":
      return { source: `export default ${JSON.stringify(sourceTextFromBytes(bytes))};\n` };
    case "bytes":
    case "wasm":
      return { source: binaryModuleSource(bytes) };
  }
}

/**
 * Embed raw bytes as a module default export. The byte string travels through
 * base64 so no byte is lost, and `atob` (a core global) turns it back into code
 * units at startup.
 */
function binaryModuleSource(bytes: Uint8Array | string): string {
  const base64 = typeof bytes === "string"
    ? Buffer.from(bytes, "latin1").toString("base64")
    : Buffer.from(bytes).toString("base64");
  return (
    `const __xt_asset_base64 = atob("${base64}");\n` +
    "const __xt_asset_bytes = new Uint8Array(__xt_asset_base64.length);\n" +
    "for (let __xt_asset_index = 0; __xt_asset_index < __xt_asset_base64.length; __xt_asset_index++) {\n" +
    "  __xt_asset_bytes[__xt_asset_index] = __xt_asset_base64.charCodeAt(__xt_asset_index);\n" +
    "}\n" +
    "export default __xt_asset_bytes;\n"
  );
}
