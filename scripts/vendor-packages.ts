/**
 * Vendored package directories shared by the fetch script and release packaging.
 *
 * Keeping one list means a package added for a link feature cannot be fetched
 * but omitted from the source archive (unicode/utf8proc used to be).
 */
export const VENDOR_PACKAGES = ["stb", "nanosvg", "miniz", "sqlite3", "wasm3", "utf8proc"] as const;

export type VendorPackage = (typeof VENDOR_PACKAGES)[number];
