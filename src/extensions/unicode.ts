/**
 * Unicode normalization, contributed as the optional `unicode` link feature.
 *
 * `String.prototype.normalize` is part of the core runtime surface, but the
 * Unicode decomposition/composition data is large enough that every program
 * should not pay for it. The driver scans the bundled program for a `normalize`
 * property name and only then compiles the vendored utf8proc sources plus the
 * bridge that installs the backend into the always-linked runtime.
 *
 * utf8proc 2.11.x carries Unicode 17.0.0 data, matching Node 22's ICU, so the
 * four normalization forms agree with Node for the characters both know. A
 * program that never reaches `normalize` links neither the data nor the bridge;
 * `--feature unicode` forces it when the call site is dynamic.
 */

import { existsSync } from "node:fs";
import { join } from "node:path";
import type { LinkFeature, ProgramUsage } from "./link-feature.js";
import { findRuntimeDir, findVendorDir } from "../driver/paths.js";

/** True when the bundled program may call `String.prototype.normalize`. */
export function hasUnicodeNormalizeUsage(usage: ProgramUsage): boolean {
  return usage.identifiers.has("normalize");
}

export const unicodeFeature: LinkFeature = {
  name: "unicode",
  description: "Unicode normalization (utf8proc) for String.prototype.normalize",
  /* The method cannot degrade gracefully: when the feature is absent it throws
   * a runtime error. A missing vendor tree is therefore a build error with the
   * `npm run vendor` instruction, like the wasm feature. */
  required: true,
  runtimeSources: () => {
    const vendor = join(findVendorDir(), "utf8proc");
    if (!existsSync(join(vendor, "utf8proc.c")) || !existsSync(join(vendor, "utf8proc_data.c"))) {
      throw new Error(
        "utf8proc sources are missing (vendor/utf8proc/utf8proc.c); run `npm run vendor` in a source " +
          "checkout, or reinstall xbintsc so the package's vendored sources are present.",
      );
    }
    return [
      join(vendor, "utf8proc.c"),
      join(findRuntimeDir(), "xt_unicode", "utf8proc_bridge.c"),
    ];
  },
  /* utf8proc.h exports dllimport stubs on Windows unless this is defined. */
  compileFlags: () => ["-DUTF8PROC_STATIC"],
  used: hasUnicodeNormalizeUsage,
};
