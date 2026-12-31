import { describe, expect, it } from "vitest";
import { VENDOR_PACKAGES } from "../../scripts/vendor-packages.js";

describe("release vendor packages", () => {
  it("ships the sources for every on-demand runtime feature", () => {
    expect([...VENDOR_PACKAGES].sort()).toEqual(
      ["miniz", "nanosvg", "sqlite3", "stb", "utf8proc", "wasm3"],
    );
  });
});
