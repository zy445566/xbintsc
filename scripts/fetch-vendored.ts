#!/usr/bin/env node
/**
 * Fetch the third-party C sources that xbintsc compiles, into `vendor/`.
 *
 * Those libraries are vendored *by version*, not committed: the repository
 * tracks neither their code nor their line count. Each entry pins an immutable
 * upstream revision and the SHA-256 of the extracted file, so a changed pin is
 * a reviewable change and a corrupted download can never reach a build.
 *
 * Layout (sibling of `runtime/`, so `findVendorDir()` can find it in a source
 * checkout, an unpacked release and an npm install alike):
 *
 *   vendor/stb/stb_image.h, stb_truetype.h
 *   vendor/nanosvg/nanosvg.h, nanosvgrast.h
 *   vendor/miniz/…                    the `compression` link feature
 *   vendor/sqlite3/sqlite3.{c,h}      the `storage` link feature
 *   vendor/wasm3/…                    the `wasm` link feature
 *   vendor/utf8proc/…                 the `unicode` link feature
 *
 * `build-gui.ts` fetches just `stb`/`nanosvg`; `npm test` fetches everything.
 * CI caches the fetched directories keyed on this script.
 *
 * Note: miniz's upstream tree has no `miniz_export.h` (its CMake build generates
 * one). The static-only shim below is written here rather than tracked.
 *
 * Run via `npm run vendor` (or `tsx scripts/fetch-vendored.ts`).
 */

import { createHash } from "node:crypto";
import { copyFileSync, existsSync, mkdirSync, readFileSync, readdirSync, rmSync, writeFileSync } from "node:fs";
import { basename, dirname, join, resolve, sep } from "node:path";
import { fileURLToPath, pathToFileURL } from "node:url";
import { gunzipSync, inflateRawSync } from "node:zlib";
import { downloadTarball } from "./fetch-tarball.js";

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..");
export const vendorDir = join(root, "vendor");

/** The vendored packages, each a directory under `vendor/`. */
export const VENDOR_PACKAGES = ["stb", "nanosvg", "miniz", "sqlite3", "wasm3", "utf8proc"] as const;
export type VendorPackage = (typeof VENDOR_PACKAGES)[number];

interface VendoredFile {
  readonly package: Exclude<VendorPackage, "sqlite3" | "wasm3" | "utf8proc">;
  readonly name: string;
  readonly url: string;
  readonly sha256: string;
}

/* Pinned upstream revisions. STB and NanoSVG have no releases, so the commit
 * is the version; miniz is pinned to the commit whose files this tree uses. */
const STB_IMAGE = "013ac3beddff3dbffafd5177e7972067cd2b5083";
const STB_TRUETYPE = "c0c982601f40183e74d84a61237e968dca08380e";
const NANOSVG = "239e102ec2c691f2902e20ace2ed36ee4a35cfe6";
const MINIZ = "2c50092b3a4010760df02e7842960abdc3f25ee3";

const RAW = "https://raw.githubusercontent.com";

const FILES: readonly VendoredFile[] = [
  {
    package: "stb",
    name: "stb_image.h",
    url: `${RAW}/nothings/stb/${STB_IMAGE}/stb_image.h`,
    sha256: "594c2fe35d49488b4382dbfaec8f98366defca819d916ac95becf3e75f4200b3",
  },
  {
    package: "stb",
    name: "stb_truetype.h",
    url: `${RAW}/nothings/stb/${STB_TRUETYPE}/stb_truetype.h`,
    sha256: "a34d8d536ce7c11b9163ab2d524721c1f4df1452cce6595c4f11d3048384f925",
  },
  {
    package: "nanosvg",
    name: "nanosvg.h",
    url: `${RAW}/memononen/nanosvg/${NANOSVG}/src/nanosvg.h`,
    sha256: "e34fd5d084be106cea972d19ce5d27fd96d17ba89f8d06bdceee058420c8b2b0",
  },
  {
    package: "nanosvg",
    name: "nanosvgrast.h",
    url: `${RAW}/memononen/nanosvg/${NANOSVG}/src/nanosvgrast.h`,
    sha256: "79a9c5f4db19debf9f3a648a1589e96d92854f245a5cb4f3d823f263785234d8",
  },
  ...(
    [
      ["miniz.c", "29a0c08c4610d20ab18381cbf18190f91b4b41d05c242376364756061b631f1d"],
      ["miniz.h", "2b9c48355793988f0d12b3cef357e52b741d744385157b59cb422237ea226501"],
      ["miniz_common.h", "d0770cc478923e33bf22820fc51bbe22b6b99c3230ce4f5fc10eea3debc75623"],
      ["miniz_tdef.c", "7b3baaa59f50116eb3e72a23302c505b76cb01cc456672f7957a74d9e7b44047"],
      ["miniz_tdef.h", "123050e3c876519828d3934899e0b003ad13a98114919d94f1e06b4b9d02a925"],
      ["miniz_tinfl.c", "7113a08a7722d671ce89b8de61fe6d02d0cadca0ff274ba357bf2a9dc85745ca"],
      ["miniz_tinfl.h", "2c89615a4cbc5de4eac5b861051849392ec698264ee7dd399ea587c592cf68d1"],
      ["miniz_zip.h", "43d09867f79993a9ba1627cb1f3bbd78d3bf5ee0c91cd6e7527aa9ca1e3aed44"],
    ] as const
  ).map(([name, sha256]) => ({
    package: "miniz" as const,
    name,
    url: `${RAW}/richgel999/miniz/${MINIZ}/${name}`,
    sha256,
  })),
];

/** miniz's static-build export shim (upstream generates it with CMake). */
const MINIZ_EXPORT_H =
  "/* Minimal export macro for a static miniz build (no DLL import/export). */\n" +
  "#ifndef MINIZ_EXPORT\n" +
  "#define MINIZ_EXPORT\n" +
  "#endif\n";

/* SQLite publishes one amalgamation zip per release; only the two files below
 * are compiled. The zip itself is pinned as well: a truncated download is a
 * download to retry, not an amalgamation to build. */
const SQLITE_PACKAGE = "sqlite-amalgamation-3540100";
const SQLITE_URL = `https://www.sqlite.org/2026/${SQLITE_PACKAGE}.zip`;
const SQLITE_ZIP_SHA256 = "0a9c8e34352dad46006aa82836d5383bff9dc6bc9ce5a60553c05aa30e6ad1f9";
const SQLITE_FILES = [
  {
    name: "sqlite3.c",
    sha256: "0c657666d819f261cc4007526ad57e1669de9949df7a8ea847aa284a2bf0ee52",
  },
  {
    name: "sqlite3.h",
    sha256: "d6c84557261893439b341d2e6c35187ae3ea24fbfd843ad94616f72d89242b8c",
  },
] as const;

/* wasm3's interpreter is fetched as one commit archive: its `source/` tree is
 * small but the headers and the `.c` files have to stay in lockstep, so a
 * single pinned tarball is the reviewable unit. Only `source/` and the license
 * are copied out; the archive's tools, tests and examples are not compiled. */
const WASM3_COMMIT = "28ecb9af6d2040e474a70f7cb7f43666740141fb";
const WASM3_TARBALL_URL = `https://github.com/wasm3/wasm3/archive/${WASM3_COMMIT}.tar.gz`;
const WASM3_TARBALL_SHA256 = "5ecbb8851bd9acb54a83be10f0536167cb0da13b007406578761672b0bd94b18";
const WASM3_PIN = `${WASM3_COMMIT} ${WASM3_TARBALL_SHA256}\n`;

/* utf8proc is the one normalization implementation the `unicode` link feature
 * compiles. 2.11.x is the line built on Unicode 17.0.0, the data version Node
 * 22's ICU exposes; a newer release would make `normalize` disagree with Node
 * for characters added in the newer Unicode version. */
const UTF8PROC_VERSION = "2.11.3";
const UTF8PROC_TARBALL_URL = `https://github.com/JuliaStrings/utf8proc/archive/refs/tags/v${UTF8PROC_VERSION}.tar.gz`;
const UTF8PROC_TARBALL_SHA256 = "abfed50b6d4da51345713661370290f4f4747263ee73dc90356299dfc7990c78";
const UTF8PROC_PIN = `${UTF8PROC_VERSION} ${UTF8PROC_TARBALL_SHA256}\n`;

function sha256(file: string): string {
  return createHash("sha256").update(readFileSync(file)).digest("hex");
}

function isPinned(file: string, digest: string): boolean {
  return existsSync(file) && sha256(file) === digest;
}

/** Download one file, refusing to leave a mismatched (stale or corrupted) file. */
function ensureFile(file: VendoredFile): void {
  const target = join(vendorDir, file.package, file.name);
  if (isPinned(target, file.sha256)) return;
  mkdirSync(dirname(target), { recursive: true });
  rmSync(target, { force: true });
  downloadTarball(target, file.url, `${file.package}/${file.name}`);
  if (isPinned(target, file.sha256)) return;
  const actual = sha256(target);
  rmSync(target, { force: true });
  throw new Error(
    `${file.package}/${file.name}: expected sha256 ${file.sha256}, got ${actual}. ` +
      "The upstream pin moved; update the URL and hash in scripts/fetch-vendored.ts deliberately.",
  );
}

/** Write the generated miniz export shim (no upstream file to download). */
function ensureMinizExportHeader(): void {
  const target = join(vendorDir, "miniz", "miniz_export.h");
  if (existsSync(target) && readFileSync(target, "utf8") === MINIZ_EXPORT_H) return;
  mkdirSync(dirname(target), { recursive: true });
  writeFileSync(target, MINIZ_EXPORT_H);
}

/** A 32-bit little-endian field of a zip record. */
function zipU32(bytes: Uint8Array, offset: number): number {
  return new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint32(offset, true);
}

/** A 16-bit little-endian field of a zip record. */
function zipU16(bytes: Uint8Array, offset: number): number {
  return new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength).getUint16(offset, true);
}

/**
 * Extract a zip archive in Node.
 *
 * An external `unzip`/`tar` is not guaranteed on every runner image, and a CI
 * cache miss (for example after editing this script) must not turn a missing
 * shell tool into a failed job. The central directory is the authoritative
 * index, so it is read instead of walking local headers; stored and deflated
 * entries cover the pinned SQLite amalgamation. Contents are pinned by SHA-256
 * after extraction, which is why the CRC is not rechecked here.
 */
function extractZip(zip: string, destination: string): void {
  const archive = readFileSync(zip);
  const SIGNATURE_EOCD = 0x06054b50;
  const SIGNATURE_CENTRAL = 0x02014b50;
  let eocd = -1;
  for (let offset = archive.length - 22; offset >= 0 && offset >= archive.length - 65557; offset--) {
    if (zipU32(archive, offset) === SIGNATURE_EOCD) {
      eocd = offset;
      break;
    }
  }
  if (eocd < 0) throw new Error(`${basename(zip)}: not a zip archive`);
  const count = zipU16(archive, eocd + 10);
  let offset = zipU32(archive, eocd + 16);
  for (let index = 0; index < count; index++) {
    if (zipU32(archive, offset) !== SIGNATURE_CENTRAL) {
      throw new Error(`${basename(zip)}: corrupt central directory`);
    }
    const method = zipU16(archive, offset + 10);
    const compressedSize = zipU32(archive, offset + 20);
    const nameLength = zipU16(archive, offset + 28);
    const extraLength = zipU16(archive, offset + 30);
    const commentLength = zipU16(archive, offset + 32);
    const localOffset = zipU32(archive, offset + 42);
    const name = Buffer.from(archive.subarray(offset + 46, offset + 46 + nameLength)).toString("utf8");
    offset += 46 + nameLength + extraLength + commentLength;
    if (name.endsWith("/")) continue;
    const localNameLength = zipU16(archive, localOffset + 26);
    const localExtraLength = zipU16(archive, localOffset + 28);
    const dataStart = localOffset + 30 + localNameLength + localExtraLength;
    const payload = archive.subarray(dataStart, dataStart + compressedSize);
    let content: Buffer;
    if (method === 0) content = Buffer.from(payload);
    else if (method === 8) content = inflateRawSync(payload);
    else throw new Error(`${basename(zip)}: unsupported compression method ${method}`);
    const target = resolve(destination, name);
    if (target !== destination && !target.startsWith(`${destination}${sep}`)) {
      throw new Error(`refusing to extract ${name} outside ${destination}`);
    }
    mkdirSync(dirname(target), { recursive: true });
    writeFileSync(target, content);
  }
}

/** Fetch the pinned SQLite amalgamation and copy out its two sources. */
function ensureSqlite(): void {
  const directory = join(vendorDir, "sqlite3");
  if (SQLITE_FILES.every((file) => isPinned(join(directory, file.name), file.sha256))) return;

  const cache = join(vendorDir, ".cache");
  mkdirSync(cache, { recursive: true });
  const zip = join(cache, `${SQLITE_PACKAGE}.zip`);
  if (!isPinned(zip, SQLITE_ZIP_SHA256)) {
    rmSync(zip, { force: true });
    downloadTarball(zip, SQLITE_URL, `${SQLITE_PACKAGE}.zip`);
    if (!isPinned(zip, SQLITE_ZIP_SHA256)) {
      const actual = sha256(zip);
      rmSync(zip, { force: true });
      throw new Error(`${SQLITE_PACKAGE}.zip: expected sha256 ${SQLITE_ZIP_SHA256}, got ${actual}`);
    }
  }

  const extracted = join(cache, SQLITE_PACKAGE);
  rmSync(extracted, { recursive: true, force: true });
  mkdirSync(extracted, { recursive: true });
  extractZip(zip, extracted);
  const sourceDir = join(extracted, SQLITE_PACKAGE);
  if (!existsSync(join(sourceDir, "sqlite3.c"))) {
    throw new Error(`expected ${SQLITE_PACKAGE}/sqlite3.c after extracting ${basename(zip)}`);
  }

  mkdirSync(directory, { recursive: true });
  for (const file of SQLITE_FILES) {
    const target = join(directory, file.name);
    copyFileSync(join(sourceDir, file.name), target);
    if (!isPinned(target, file.sha256)) {
      const actual = sha256(target);
      rmSync(target, { force: true });
      throw new Error(`sqlite3/${file.name}: expected sha256 ${file.sha256}, got ${actual}`);
    }
  }
  rmSync(extracted, { recursive: true, force: true });
  rmSync(zip, { force: true });
}

/** Read a NUL/space-padded text field out of a tar block. */
function tarText(bytes: Uint8Array, start: number, length: number): string {
  let end = start;
  while (end < start + length && bytes[end] !== 0) end++;
  return Buffer.from(bytes.subarray(start, end)).toString("utf8").replace(/\s+$/, "");
}

/** Read an octal field (tar pads it with spaces and/or NULs). */
function tarSize(bytes: Uint8Array, start: number, length: number): number {
  const text = tarText(bytes, start, length);
  return text.length === 0 ? 0 : parseInt(text, 8);
}

/**
 * Extract selected members of a gzip-compressed tarball.
 *
 * An external `tar` is not reliable here: an older bsdtar on the Windows
 * runners rejects this archive, and a runner image may not ship `tar` at all.
 * Node's gzip decoder plus a minimal ustar reader keeps a cache miss working —
 * the GitHub archive is plain ustar. Only regular files under the named members
 * are written; directories, symlinks and the other repository trees are
 * skipped (which is also why the wasm3 archive's platform symlinks cannot
 * break extraction).
 */
function extractTarball(tarball: string, destination: string, members: readonly string[]): void {
  const archive = gunzipSync(readFileSync(tarball));
  const wanted = (path: string): boolean =>
    members.some((member) => path === member || path.startsWith(`${member}/`));
  let offset = 0;
  while (offset + 512 <= archive.length) {
    const header = archive.subarray(offset, offset + 512);
    /* Two zero blocks mark the end of the archive; one is enough to stop. */
    if (header.every((byte) => byte === 0)) return;
    const name = tarText(header, 0, 100);
    const prefix = tarText(header, 345, 155);
    const type = header[156] === 0 ? "0" : String.fromCharCode(header[156]);
    const size = tarSize(header, 124, 12);
    const path = prefix.length > 0 ? `${prefix}/${name}` : name;
    const dataStart = offset + 512;
    const next = dataStart + Math.ceil(size / 512) * 512;
    if ((type === "0" || type === "7") && wanted(path)) {
      const target = resolve(destination, path);
      if (target !== destination && !target.startsWith(`${destination}${sep}`)) {
        throw new Error(`refusing to extract ${path} outside ${destination}`);
      }
      mkdirSync(dirname(target), { recursive: true });
      writeFileSync(target, archive.subarray(dataStart, dataStart + size));
    }
    offset = next;
  }
  throw new Error(`${basename(tarball)}: truncated tar archive`);
}

/**
 * Fetch the pinned wasm3 archive and copy its interpreter sources into
 * `vendor/wasm3`. A `.pin` marker records the commit and tarball hash, so an
 * already-fetched tree is reused without touching the network and a changed
 * pin re-extracts instead of silently mixing revisions.
 */
function ensureWasm3(): void {
  const directory = join(vendorDir, "wasm3");
  const pin = join(directory, ".pin");
  if (
    existsSync(join(directory, "wasm3.h")) &&
    existsSync(pin) &&
    readFileSync(pin, "utf8").replace(/\r\n/g, "\n") === WASM3_PIN
  ) {
    return;
  }

  const cache = join(vendorDir, ".cache");
  mkdirSync(cache, { recursive: true });
  const tarball = join(cache, `wasm3-${WASM3_COMMIT}.tar.gz`);
  if (!isPinned(tarball, WASM3_TARBALL_SHA256)) {
    rmSync(tarball, { force: true });
    downloadTarball(tarball, WASM3_TARBALL_URL, `wasm3-${WASM3_COMMIT}.tar.gz`);
    if (!isPinned(tarball, WASM3_TARBALL_SHA256)) {
      const actual = sha256(tarball);
      rmSync(tarball, { force: true });
      throw new Error(`wasm3-${WASM3_COMMIT}.tar.gz: expected sha256 ${WASM3_TARBALL_SHA256}, got ${actual}`);
    }
  }

  const extracted = join(cache, `wasm3-${WASM3_COMMIT}`);
  rmSync(extracted, { recursive: true, force: true });
  mkdirSync(extracted, { recursive: true });
  const archiveRoot = `wasm3-${WASM3_COMMIT}`;
  extractTarball(tarball, extracted, [`${archiveRoot}/source`, `${archiveRoot}/LICENSE`]);
  const sourceDir = join(extracted, archiveRoot, "source");
  if (!existsSync(join(sourceDir, "wasm3.h"))) {
    throw new Error(`expected ${archiveRoot}/source/wasm3.h after extracting the archive`);
  }

  rmSync(directory, { recursive: true, force: true });
  mkdirSync(directory, { recursive: true });
  for (const entry of readdirSync(sourceDir, { withFileTypes: true })) {
    if (!entry.isFile()) continue;
    if (!entry.name.endsWith(".c") && !entry.name.endsWith(".h")) continue;
    copyFileSync(join(sourceDir, entry.name), join(directory, entry.name));
  }
  const license = join(extracted, `wasm3-${WASM3_COMMIT}`, "LICENSE");
  if (existsSync(license)) copyFileSync(license, join(directory, "LICENSE"));
  writeFileSync(pin, WASM3_PIN);
  rmSync(extracted, { recursive: true, force: true });
  rmSync(tarball, { force: true });
}

/**
 * Fetch the pinned utf8proc release and copy the C sources the `unicode` link
 * feature compiles into `vendor/utf8proc`. A `.pin` marker records the version
 * and tarball hash, so an existing tree is reused without network access.
 */
function ensureUtf8proc(): void {
  const directory = join(vendorDir, "utf8proc");
  const pin = join(directory, ".pin");
  const wanted = ["utf8proc.c", "utf8proc.h", "utf8proc_data.c", "LICENSE.md"] as const;
  if (
    wanted.every((name) => existsSync(join(directory, name))) &&
    existsSync(pin) &&
    readFileSync(pin, "utf8").replace(/\r\n/g, "\n") === UTF8PROC_PIN
  ) {
    return;
  }

  const cache = join(vendorDir, ".cache");
  mkdirSync(cache, { recursive: true });
  const tarball = join(cache, `utf8proc-${UTF8PROC_VERSION}.tar.gz`);
  if (!isPinned(tarball, UTF8PROC_TARBALL_SHA256)) {
    rmSync(tarball, { force: true });
    downloadTarball(tarball, UTF8PROC_TARBALL_URL, `utf8proc-${UTF8PROC_VERSION}.tar.gz`);
    if (!isPinned(tarball, UTF8PROC_TARBALL_SHA256)) {
      const actual = sha256(tarball);
      rmSync(tarball, { force: true });
      throw new Error(
        `utf8proc-${UTF8PROC_VERSION}.tar.gz: expected sha256 ${UTF8PROC_TARBALL_SHA256}, got ${actual}`,
      );
    }
  }

  const extracted = join(cache, `utf8proc-${UTF8PROC_VERSION}`);
  rmSync(extracted, { recursive: true, force: true });
  mkdirSync(extracted, { recursive: true });
  const archiveRoot = `utf8proc-${UTF8PROC_VERSION}`;
  extractTarball(
    tarball,
    extracted,
    wanted.map((name) => `${archiveRoot}/${name}`),
  );
  const sourceDir = join(extracted, archiveRoot);
  for (const name of wanted) {
    if (!existsSync(join(sourceDir, name))) {
      throw new Error(`expected ${archiveRoot}/${name} after extracting the utf8proc archive`);
    }
  }

  rmSync(directory, { recursive: true, force: true });
  mkdirSync(directory, { recursive: true });
  for (const name of wanted) copyFileSync(join(sourceDir, name), join(directory, name));
  writeFileSync(pin, UTF8PROC_PIN);
  rmSync(extracted, { recursive: true, force: true });
  rmSync(tarball, { force: true });
}

/**
 * Ensure the requested vendored packages exist and match their pins.
 * Downloads only what is missing; everything else is a content check.
 */
export function ensureVendoredSources(packages: readonly VendorPackage[] = VENDOR_PACKAGES): void {
  for (const name of packages) {
    if (name === "sqlite3") {
      ensureSqlite();
      continue;
    }
    if (name === "wasm3") {
      ensureWasm3();
      continue;
    }
    if (name === "utf8proc") {
      ensureUtf8proc();
      continue;
    }
    for (const file of FILES) {
      if (file.package === name) ensureFile(file);
    }
    if (name === "miniz") ensureMinizExportHeader();
  }
}

const invokedDirectly =
  process.argv[1] !== undefined && import.meta.url === pathToFileURL(process.argv[1]).href;

if (invokedDirectly) {
  try {
    ensureVendoredSources();
    console.log("xbintsc: vendored sources are present and match their pins");
  } catch (error) {
    console.error(`xbintsc: ${error instanceof Error ? error.message : String(error)}`);
    process.exit(1);
  }
}
