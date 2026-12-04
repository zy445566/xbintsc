#!/usr/bin/env node
/**
 * Generate the Unicode normalization tables the runtime uses for
 * `String.prototype.normalize`.
 *
 * `runtime/xt_unicode_norm_data.h` is committed, so a normal build never runs
 * this script. Regenerate it only when the Unicode version changes:
 *
 *   npx tsx scripts/gen-unicode-normalization.ts
 *
 * The two UCD text files are downloaded from unicode.org (pinned version and
 * SHA-256) into `vendor/unicode/`, which is ignored by git like every other
 * vendored source. Pass `--data-dir <dir>` to read files that are already on
 * disk instead.
 *
 * The emitted tables cover everything NFC/NFD/NFKC/NFKD need:
 *
 *   - canonical and compatibility decompositions (recursive application is
 *     done at run time, so only the direct mapping is stored);
 *   - canonical combining classes;
 *   - primary composites, with the full composition exclusions applied
 *     (CompositionExclusions.txt, singleton mappings, and decompositions whose
 *     first character is a non-starter).
 *
 * Hangul syllables are algorithmic and have no table entries.
 */

import { createHash } from "node:crypto";
import { existsSync, mkdirSync, readFileSync, writeFileSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";

const UNICODE_VERSION = "17.0.0";
const BASE = `https://www.unicode.org/Public/${UNICODE_VERSION}/ucd`;
const FILES = [
  {
    name: "UnicodeData.txt",
    url: `${BASE}/UnicodeData.txt`,
    sha256: "2e1efc1dcb59c575eedf5ccae60f95229f706ee6d031835247d843c11d96470c",
  },
  {
    name: "CompositionExclusions.txt",
    url: `${BASE}/CompositionExclusions.txt`,
    sha256: "2f239196ef3b5b61db5cc476e9bd80f534d15aa1b74e1be1dea5d042a344c85f",
  },
] as const;

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
const output = join(root, "runtime", "xt_unicode_norm_data.h");

interface Decomposition {
  readonly code: number;
  readonly parts: readonly number[];
  readonly compatibility: boolean;
}

interface Composition {
  readonly first: number;
  readonly second: number;
  readonly composite: number;
}

function sha256(data: Buffer): string {
  return createHash("sha256").update(data).digest("hex");
}

async function load(name: string, url: string, expected: string, dataDir: string): Promise<string> {
  const path = join(dataDir, name);
  if (existsSync(path)) {
    const data = readFileSync(path);
    if (sha256(data) === expected) return data.toString("utf8");
  }
  process.stdout.write(`downloading ${url}\n`);
  const response = await fetch(url);
  if (!response.ok) throw new Error(`${url}: HTTP ${response.status}`);
  const data = Buffer.from(await response.arrayBuffer());
  const digest = sha256(data);
  if (digest !== expected) throw new Error(`${url}: SHA-256 ${digest}, expected ${expected}`);
  mkdirSync(dataDir, { recursive: true });
  writeFileSync(path, data);
  return data.toString("utf8");
}

function parseUnicodeData(text: string): { decompositions: Decomposition[]; combining: Map<number, number> } {
  const decompositions: Decomposition[] = [];
  const combining = new Map<number, number>();
  for (const line of text.split("\n")) {
    if (line.length === 0) continue;
    const fields = line.split(";");
    const code = Number.parseInt(fields[0] ?? "", 16);
    if (!Number.isFinite(code)) continue;
    const combiningClass = Number.parseInt(fields[3] ?? "0");
    if (combiningClass > 0) combining.set(code, combiningClass);
    const raw = fields[5] ?? "";
    if (raw.length === 0) continue;
    const compatibility = raw.startsWith("<");
    const parts = raw
      .replace(/^<[^>]*>\s*/, "")
      .split(/\s+/)
      .filter((part) => part.length > 0)
      .map((part) => Number.parseInt(part, 16));
    decompositions.push({ code, parts, compatibility });
  }
  decompositions.sort((a, b) => a.code - b.code);
  return { decompositions, combining };
}

function parseExclusions(text: string): Set<number> {
  const excluded = new Set<number>();
  for (const line of text.split("\n")) {
    const match = /^([0-9A-Fa-f]+)/.exec(line.trim());
    if (match?.[1]) excluded.add(Number.parseInt(match[1], 16));
  }
  return excluded;
}

function buildCompositions(
  decompositions: readonly Decomposition[],
  combining: ReadonlyMap<number, number>,
  excluded: ReadonlySet<number>,
): Composition[] {
  const compositions: Composition[] = [];
  const seen = new Set<number>();
  for (const entry of decompositions) {
    if (entry.compatibility || entry.parts.length !== 2) continue;
    if (excluded.has(entry.code)) continue;
    const first = entry.parts[0];
    const second = entry.parts[1];
    if (first === undefined || second === undefined) continue;
    // A decomposition that starts with a non-starter never composes; the
    // starter stays the source character instead.
    if ((combining.get(first) ?? 0) !== 0) continue;
    const key = first * 0x110000 + second;
    if (seen.has(key)) continue;
    seen.add(key);
    compositions.push({ first, second, composite: entry.code });
  }
  compositions.sort((a, b) => a.first * 0x110000 + a.second - (b.first * 0x110000 + b.second));
  return compositions;
}

function hex(value: number): string {
  return `0x${value.toString(16).toUpperCase()}`;
}

function emitArray(name: string, values: readonly string[], perLine: number): string {
  const lines: string[] = [`static const uint32_t ${name}[] = {`];
  for (let index = 0; index < values.length; index += perLine) {
    lines.push(`  ${values.slice(index, index + perLine).join(", ")},`);
  }
  lines.push("};", "");
  return lines.join("\n");
}

function generate(
  version: string,
  decompositions: readonly Decomposition[],
  combining: ReadonlyMap<number, number>,
  compositions: readonly Composition[],
): string {
  const data: string[] = [];
  const entries: string[] = [];
  for (const entry of decompositions) {
    entries.push(
      `  { ${hex(entry.code)}, ${entry.parts.length === 0 ? 0 : data.length}, ${entry.parts.length}, ${
        entry.compatibility ? 1 : 0
      } },`,
    );
    for (const part of entry.parts) data.push(hex(part));
  }

  const combiningEntries = [...combining.entries()]
    .sort((a, b) => a[0] - b[0])
    .map(([code, combiningClass]) => `  { ${hex(code)}, ${combiningClass} },`);
  const compositionEntries = compositions.map(
    (item) => `  { ${hex(item.first)}, ${hex(item.second)}, ${hex(item.composite)} },`,
  );

  return [
    `/* Generated by scripts/gen-unicode-normalization.ts from Unicode ${version}. Do not edit. */`,
    `/* Unicode data is © Unicode, Inc.; see https://www.unicode.org/terms_of_use.html. */`,
    "#ifndef XT_UNICODE_NORM_DATA_H",
    "#define XT_UNICODE_NORM_DATA_H",
    "",
    "#include <stdint.h>",
    "",
    "typedef struct {",
    "  uint32_t code;",
    "  uint16_t offset;",
    "  uint8_t length;",
    "  uint8_t compatibility;",
    "} xt_norm_decomposition;",
    "",
    "typedef struct {",
    "  uint32_t code;",
    "  uint8_t combining_class;",
    "} xt_norm_combining_class;",
    "",
    "typedef struct {",
    "  uint32_t first;",
    "  uint32_t second;",
    "  uint32_t composite;",
    "} xt_norm_composition;",
    "",
    emitArray("XT_NORM_DECOMPOSITION_DATA", data, 8),
    "static const xt_norm_decomposition XT_NORM_DECOMPOSITIONS[] = {",
    ...entries,
    "};",
    "",
    "static const xt_norm_combining_class XT_NORM_COMBINING_CLASSES[] = {",
    ...combiningEntries,
    "};",
    "",
    "static const xt_norm_composition XT_NORM_COMPOSITIONS[] = {",
    ...compositionEntries,
    "};",
    "",
    "#endif",
    "",
  ].join("\n");
}

async function main(): Promise<void> {
  const dataDirArg = process.argv.indexOf("--data-dir");
  const dataDir =
    dataDirArg >= 0 && process.argv[dataDirArg + 1] ? resolve(process.argv[dataDirArg + 1] as string) : join(root, "vendor", "unicode");
  const unicode = await load(FILES[0].name, FILES[0].url, FILES[0].sha256, dataDir);
  const exclusions = await load(FILES[1].name, FILES[1].url, FILES[1].sha256, dataDir);
  const parsed = parseUnicodeData(unicode);
  const compositions = buildCompositions(parsed.decompositions, parsed.combining, parseExclusions(exclusions));
  const header = generate(UNICODE_VERSION, parsed.decompositions, parsed.combining, compositions);
  writeFileSync(output, header);
  process.stdout.write(
    `wrote ${output}: ${parsed.decompositions.length} decompositions, ${parsed.combining.size} combining classes, ${compositions.length} composites\n`,
  );
}

void main();
