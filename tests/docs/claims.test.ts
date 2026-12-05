import { existsSync } from "node:fs";
import { dirname, join, resolve } from "node:path";
import { fileURLToPath } from "node:url";
import { describe, expect, it } from "vitest";
import { readTextFile } from "../platform.js";

/**
 * `structure.test.ts` keeps the documentation layout honest (one page per area,
 * bilingual, indexed). These checks keep the *content* honest.
 *
 * Every entry pairs an implementation in the tree with a claim that must not
 * survive in the docs once it lands. Merging a feature without deleting its
 * "unimplemented" row is the most common kind of doc drift, and it is invisible
 * to a layout test, so each entry fails with the page and the row to fix.
 */

const root = resolve(dirname(fileURLToPath(import.meta.url)), "..", "..");

interface Claim {
  /** Feature name, used in the assertion message. */
  feature: string;
  /** Files whose presence means the feature is implemented. */
  implemented: string[];
  page: string;
  /** A stale description that must not appear any more. */
  stale: RegExp;
  /** Text the page must now carry, when the feature has a partial home there. */
  fresh?: RegExp;
}

const CLAIMS: Claim[] = [
  {
    feature: "String.prototype.normalize",
    implemented: ["runtime/xt_unicode/utf8proc_bridge.c", "src/extensions/unicode.ts"],
    page: "doc/unimplemented/toolchain.md",
    stale: /normalize[^|\n]*(missing|✗)|(missing|✗)[^|\n]*normalize/i,
    fresh: /normalize/,
  },
  {
    feature: "Intl.Segmenter",
    implemented: ["runtime/xt_intl.c"],
    page: "doc/unimplemented/stdlib.md",
    /* `Intl` used to be listed as one unimplemented group; the runtime now has
       `Intl.Segmenter`, so the page has to say so instead of claiming there is
       no `Intl` runtime at all. */
    stale: /\| `Intl`,/,
    fresh: /Intl\.Segmenter/,
  },
  {
    feature: "fs callback forms",
    implemented: [
      "tests/e2e/compile-node-fs-callbacks.test.ts",
      "runtime/ext_node/fs/async_api.c",
    ],
    page: "doc/unimplemented/node/fs.md",
    stale: /callback-style async file operations/,
  },
];

describe("documentation claims match the code", () => {
  for (const claim of CLAIMS) {
    it(`${claim.feature}: \`${claim.page}\` is up to date`, () => {
      const shipped = claim.implemented.some((file) => existsSync(join(root, file)));
      expect(shipped, `${claim.feature} does not look implemented (${claim.implemented.join(", ")})`).toBe(true);
      const page = readTextFile(join(root, claim.page));
      expect(claim.stale.test(page), `${claim.page} still claims ${claim.feature} is unimplemented`).toBe(false);
      if (claim.fresh) {
        expect(claim.fresh.test(page), `${claim.page} does not mention ${claim.feature}`).toBe(true);
      }
    });
  }
});
