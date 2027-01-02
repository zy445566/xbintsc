import { existsSync, mkdirSync, mkdtempSync, rmSync, writeFileSync } from "node:fs";
import { tmpdir } from "node:os";
import { join } from "node:path";
import { afterEach, describe, expect, it, vi } from "vitest";
import { ensureTarballSource, type VendorFetchContext } from "../../scripts/gui-vendor-source.js";
import { downloadTarball } from "../../scripts/fetch-tarball.js";

vi.mock("../../scripts/fetch-tarball.js", () => ({ downloadTarball: vi.fn() }));

const download = vi.mocked(downloadTarball);
const directories: string[] = [];

afterEach(() => {
  download.mockReset();
  while (directories.length > 0) rmSync(directories.pop()!, { recursive: true, force: true });
});

function temporaryDirectory(): string {
  const directory = mkdtempSync(join(tmpdir(), "xbintsc-gui-vendor-"));
  directories.push(directory);
  return directory;
}

describe("ensureTarballSource", () => {
  it("downloads through the retrying downloader before extracting", () => {
    const vendorDir = temporaryDirectory();
    download.mockImplementation((destination: string) => writeFileSync(destination, "tarball"));
    const commands: string[][] = [];
    const context: VendorFetchContext = {
      vendorDir,
      run: (command, args) => {
        commands.push([command, ...args]);
        const extracted = join(vendorDir, "brotli-1.1.0");
        mkdirSync(extracted, { recursive: true });
        writeFileSync(join(extracted, "CMakeLists.txt"), "");
      },
      fail: (message) => {
        throw new Error(message);
      },
    };

    const result = ensureTarballSource(
      context,
      "brotli",
      "https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.1.0",
      "brotli-1.1.0",
    );

    expect(result).toBe(join(vendorDir, "brotli"));
    expect(download).toHaveBeenCalledTimes(1);
    expect(download).toHaveBeenCalledWith(
      join(vendorDir, "brotli.tar.xz"),
      "https://codeload.github.com/google/brotli/tar.gz/refs/tags/v1.1.0",
      "brotli",
    );
    expect(commands).toEqual([["tar", "-xf", join(vendorDir, "brotli.tar.xz"), "-C", vendorDir]]);
    expect(existsSync(join(vendorDir, "brotli", "CMakeLists.txt"))).toBe(true);
    expect(existsSync(join(vendorDir, "brotli.tar.xz"))).toBe(false);
  });
});
