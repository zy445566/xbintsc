/*
 * The zlib/gzip/raw-DEFLATE codec behind `node:zlib`.
 *
 * The module surface (`zlib.c`) and the `stream/promises` pipeline both need the
 * same byte-level codec, so the format handling lives here instead of inside the
 * module's exported functions. Compression is performed by miniz when the
 * optional `compression` link feature registered it; without that feature the
 * encoder falls back to DEFLATE *stored* blocks (a valid stream that does not
 * shrink), and the decoder can only read stored blocks.
 */

#ifndef XT_ZLIB_CODEC_H
#define XT_ZLIB_CODEC_H

#include <stddef.h>
#include <stdint.h>

#include "../../rt.h"

#ifdef __cplusplus
extern "C" {
#endif

/** Wire format of a DEFLATE payload. */
typedef enum {
  XT_ZLIB_FORMAT_RAW = 0,  /* RFC 1951 raw DEFLATE (deflateRaw/inflateRaw) */
  XT_ZLIB_FORMAT_ZLIB = 1, /* RFC 1950 zlib wrapper (deflate/inflate) */
  XT_ZLIB_FORMAT_GZIP = 2, /* RFC 1952 gzip wrapper (gzip/gunzip) */
} xt_zlib_format;

/** Outcome of a codec call. `XT_ZLIB_OK` is zero so `if (status)` works. */
typedef enum {
  XT_ZLIB_OK = 0,
  XT_ZLIB_ERR_MEMORY = 1,
  XT_ZLIB_ERR_DATA = 2,        /* bad header, corrupt stream, checksum mismatch */
  XT_ZLIB_ERR_UNSUPPORTED = 3, /* compressed input, but miniz is not linked */
  XT_ZLIB_ERR_CODEC = 4,       /* brotli/zstd: no codec is linked at all */
} xt_zlib_status;

/** miniz-backed raw-DEFLATE functions installed by the `compression` feature. */
typedef unsigned char *(*xt_zlib_compress_fn)(const unsigned char *data, size_t length, size_t *out_length);
typedef unsigned char *(*xt_zlib_inflate_fn)(const unsigned char *data, size_t length, size_t *out_length);

/** Called by `compression_bridge.c` before `main`; NULL restores the fallback. */
void xt_zlib_register_compression(xt_zlib_compress_fn compress_fn, xt_zlib_inflate_fn inflate_fn);

/** `data` is borrowed; `*out` is `malloc`ed on success and freed by the caller. */
xt_zlib_status xt_zlib_encode(xt_zlib_format format, const unsigned char *data, size_t length,
                              unsigned char **out, size_t *outLength);
xt_zlib_status xt_zlib_decode(xt_zlib_format format, const unsigned char *data, size_t length,
                              unsigned char **out, size_t *outLength);
/** Decode a gzip stream when it starts with the gzip magic, a zlib stream otherwise. */
xt_zlib_status xt_zlib_decode_auto(const unsigned char *data, size_t length, unsigned char **out,
                                   size_t *outLength);

/** CRC-32 (IEEE 802.3), as `zlib.crc32` and the gzip trailer use. */
uint32_t xt_zlib_crc32(const unsigned char *data, size_t length, uint32_t seed);

/**
 * Apply one `create*()` descriptor (`gzip`, `gunzip`, `deflate`, `inflate`,
 * `deflateRaw`, `inflateRaw`, `unzip`, ...) to a whole buffer. Used by
 * `stream/promises.pipeline`; brotli/zstd descriptors report
 * `XT_ZLIB_ERR_CODEC`.
 */
xt_zlib_status xt_zlib_apply_transform(xt_value transform, const unsigned char *data, size_t length,
                                       unsigned char **out, size_t *outLength);

#ifdef __cplusplus
}
#endif

#endif /* XT_ZLIB_CODEC_H */
