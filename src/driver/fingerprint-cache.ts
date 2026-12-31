/**
 * Persistent per-file fingerprints for the incremental build key.
 *
 * A cache hit used to re-read and hash the whole runtime, vendored sources and
 * compiler source tree before the output could be reused. The content still
 * defines the key, but unchanged files keep their recorded digest while only
 * their stat metadata is checked. New or changed files are read again.
 */

import { mkdirSync, readFileSync, renameSync, statSync, writeFileSync } from "node:fs";
import { join } from "node:path";
import { hashParts } from "./cache.js";

export interface FingerprintFile {
  /** Stable name contributed to the aggregate hash. */
  readonly part: string;
  /** Absolute path whose bytes produce the digest. */
  readonly path: string;
}

interface StoredFile extends FingerprintFile {
  readonly stamp: string;
  readonly digest: string;
}

interface StoredEntry {
  readonly fingerprint: string;
  readonly files: readonly StoredFile[];
}

interface StoredCache {
  readonly version: 1;
  readonly compilerVersion: string;
  readonly entries: Record<string, StoredEntry>;
}

export type FileDigest = (path: string) => string;

function fileStamp(path: string): string {
  const stats = statSync(path, { bigint: true });
  return `${stats.size}:${stats.mtimeNs}:${stats.ctimeNs}:${stats.ino}`;
}

export class FingerprintCache {
  private entries: Record<string, StoredEntry> = {};
  private dirty = false;

  constructor(
    private readonly directory: string | undefined,
    private readonly compilerVersion: string,
  ) {
    this.load();
  }

  private get cachePath(): string {
    return join(this.directory!, "fingerprint-cache.json");
  }

  private load(): void {
    if (!this.directory) return;
    try {
      const parsed = JSON.parse(readFileSync(this.cachePath, "utf8")) as StoredCache;
      if (
        parsed.version === 1 &&
        parsed.compilerVersion === this.compilerVersion &&
        parsed.entries !== null &&
        typeof parsed.entries === "object"
      ) {
        this.entries = parsed.entries;
      }
    } catch {
      // A missing or corrupt fingerprint cache is rebuilt from the files.
    }
  }

  /** Return the aggregate content fingerprint, reading only changed files. */
  fingerprint(key: string, files: readonly FingerprintFile[], digest: FileDigest): string {
    const previous = this.entries[key];
    const previousByPath = new Map((previous?.files ?? []).map((file) => [file.path, file]));
    const stored: StoredFile[] = [];
    let reusable = previous !== undefined && previous.files.length === files.length;

    for (let index = 0; index < files.length; index++) {
      const file = files[index]!;
      const stamp = fileStamp(file.path);
      const cached = previousByPath.get(file.path);
      const fileDigest =
        cached && cached.part === file.part && cached.stamp === stamp ? cached.digest : digest(file.path);
      if (reusable) {
        const prior = previous!.files[index]!;
        if (prior.path !== file.path || prior.part !== file.part || prior.stamp !== stamp) reusable = false;
      }
      stored.push({ part: file.part, path: file.path, stamp, digest: fileDigest });
    }

    if (reusable && previous) return previous.fingerprint;

    const parts: string[] = [];
    for (const file of stored) parts.push(file.part, file.digest);
    const fingerprint = hashParts(parts);
    this.entries[key] = { fingerprint, files: stored };
    this.dirty = true;
    return fingerprint;
  }

  save(): void {
    if (!this.directory || !this.dirty) return;
    mkdirSync(this.directory, { recursive: true });
    const data: StoredCache = {
      version: 1,
      compilerVersion: this.compilerVersion,
      entries: this.entries,
    };
    const temporary = join(this.directory, `fingerprint-cache.${process.pid}.${Date.now()}.tmp`);
    writeFileSync(temporary, JSON.stringify(data));
    renameSync(temporary, this.cachePath);
    this.dirty = false;
  }
}
