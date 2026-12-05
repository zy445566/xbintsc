/**
 * The optional `unicode` link feature behind `String.prototype.normalize`.
 *
 * The method itself is always present; the Unicode tables and utf8proc are
 * linked only when the usage scan sees a `normalize` reference or the user
 * forces the feature.
 */

import { expect, it } from "vitest";
import { describeE2E } from "./harness.js";

describeE2E(
  "unicode link feature",
  (harness) => {
    it("links automatically when the program references normalize", () => {
      const source = `console.log("\\u00e9".normalize("NFD").length);`;
      expect(harness.runProgram(source)).toBe("2");
    });

    it("explains how to enable the feature instead of silently doing nothing", () => {
      const source = `console.log("\\u00e9".normalize("NFC"));`;
      const result = harness.runProgramFull(source, { noFeatures: ["unicode"] });
      expect(result.status).not.toBe(0);
      expect(result.stderr).toContain("requires the 'unicode' link feature");
    });

    it("can be forced for a call site the usage scan cannot see", () => {
      const source = `
      const key = "norm" + "alize";
      const text = "\\u00e9";
      const result = (text as unknown as Record<string, (form: string) => string>)[key]("NFD");
      console.log(result.length);
    `;
      expect(harness.runProgram(source, { features: ["unicode"] })).toBe("2");
    });
  },
  { requiresVendor: "utf8proc" },
);
