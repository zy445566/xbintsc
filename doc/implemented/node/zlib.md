# `zlib`

> Part of [Node extension: implemented](../node.md) · [简体中文](../../zh-CN/implemented/node/zlib.md)

Location: `src/extensions/node/zlib/index.ts`, `runtime/ext_node/zlib/codec.c`,
`runtime/ext_node/zlib/zlib.c`

Both directions (compress and decompress) are implemented for gzip (RFC 1952),
zlib (RFC 1950) and raw DEFLATE (RFC 1951).

## Sync API

| Function | Notes |
| --- | --- |
| `deflateSync(buf)` / `inflateSync(buf)` | zlib wrapper, Adler-32 checked |
| `deflateRawSync(buf)` / `inflateRawSync(buf)` | raw DEFLATE |
| `gzipSync(buf)` / `gunzipSync(buf)` | gzip wrapper, CRC-32 and ISIZE checked; `FEXTRA` / `FNAME` / `FCOMMENT` / `FHCRC` headers are parsed |
| `unzipSync(buf)` | gzip when the gzip magic is present, zlib otherwise |
| `crc32(data[, value])` | IEEE CRC-32; `value` continues a previous checksum |
| `constants` / `Z_DEFAULT_WINDOWBITS` | the `Z_*` flush, error and strategy values |

Input may be a string, `Buffer` or typed array; the result is always a `Buffer`.
Corrupt input throws an `Error` whose `.code` is a zlib code (`Z_DATA_ERROR`).
The `options` argument (`level`, `dictionary`, ...) is ignored.

## Transform descriptors

`createGzip`, `createGunzip`, `createDeflate`, `createInflate`,
`createDeflateRaw`, `createInflateRaw` and `createUnzip` return descriptors that
[`stream/promises`](./stream-promises.md) `pipeline` applies to the whole
payload. They are not `Transform` instances: they have no `write` / `on` /
`pipe`, so use them only as a pipeline stage.

## Compression backend

Compression and decompression use the optional **`compression` link feature**
(miniz). The feature is selected automatically when the program mentions a zlib
name, and its sources come from `vendor/miniz` (`npm run vendor`).

Without miniz the encoder falls back to DEFLATE stored blocks (a valid stream
that does not shrink) and the decoder only accepts stored blocks; compressed
input then throws with a message naming the missing link feature.

## Limitations

- Only single-member gzip streams are decoded; concatenated members are
  rejected as corrupt data.
- zlib streams with a preset dictionary are rejected.
- Brotli and zstd are not linked: `createBrotliCompress` /
  `createBrotliDecompress` / `createZstdCompress` / `createZstdDecompress` are
  descriptors that report a clear error when a pipeline applies them, and
  `zstdCompressSync` / `zstdDecompressSync` throw the same error.
- Transforms are whole-buffer: a pipeline stage processes the complete payload
  at once rather than streaming chunks through the codec.
