/**
 * Node's `zlib` module.
 *
 * The byte-level codec lives in `runtime/ext_node/zlib/codec.c` (miniz-backed
 * when the `compression` link feature is selected, DEFLATE stored blocks
 * otherwise). This module contributes the sync helpers (`gzipSync`,
 * `gunzipSync`, `inflateSync`, ...), `crc32`, `constants` and the `create*()`
 * transform descriptors consumed by `stream/promises.pipeline`.
 */

import type { NodeModule } from "../module.js";
import { resolveFrom } from "../module.js";
import type { ModuleExports } from "../../registry.js";

const exports: ModuleExports = {
  crc32: { symbol: "xt_node_crc32" },
  constants: { valueSymbol: "xt_zlib_constants_value" },
  Z_DEFAULT_WINDOWBITS: { valueSymbol: "xt_zlib_default_windowbits_value" },
  deflateSync: { symbol: "xt_node_deflate_sync" },
  deflateRawSync: { symbol: "xt_node_deflate_raw_sync" },
  inflateSync: { symbol: "xt_node_inflate_sync" },
  inflateRawSync: { symbol: "xt_node_inflate_raw_sync" },
  gzipSync: { symbol: "xt_node_gzip_sync" },
  gunzipSync: { symbol: "xt_node_gunzip_sync" },
  unzipSync: { symbol: "xt_node_unzip_sync" },
  createDeflate: { symbol: "xt_node_create_deflate" },
  createDeflateRaw: { symbol: "xt_node_create_deflate_raw" },
  createInflate: { symbol: "xt_node_create_inflate" },
  createInflateRaw: { symbol: "xt_node_create_inflate_raw" },
  createGzip: { symbol: "xt_node_create_gzip" },
  createGunzip: { symbol: "xt_node_create_gunzip" },
  createUnzip: { symbol: "xt_node_create_unzip" },
  createBrotliCompress: { symbol: "xt_node_create_brotli_compress" },
  createBrotliDecompress: { symbol: "xt_node_create_brotli_decompress" },
  createZstdCompress: { symbol: "xt_node_create_zstd_compress" },
  createZstdDecompress: { symbol: "xt_node_create_zstd_decompress" },
  zstdCompressSync: { symbol: "xt_node_zstd_compress_sync" },
  zstdDecompressSync: { symbol: "xt_node_zstd_decompress_sync" },
};

export const zlibModule: NodeModule = {
  name: "zlib",
  runtimeSources: () => [
    resolveFrom(import.meta.url, "../../../../runtime/ext_node/zlib/codec.c"),
    resolveFrom(import.meta.url, "../../../../runtime/ext_node/zlib/zlib.c"),
  ],
  builtins: () => ({
    createGzip: { symbol: "xt_node_create_gzip" },
    crc32: { symbol: "xt_node_crc32" },
  }),
  exports: () => exports,
};
