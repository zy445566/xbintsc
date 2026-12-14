/*
 * Node.js `zlib` module for xbintsc.
 *
 * The byte-level codec (DEFLATE, gzip and zlib framing, checksums) lives in
 * `codec.c`. This file is the module surface: the sync helpers, the `create*()`
 * transform descriptors consumed by `stream/promises.pipeline`, `crc32` and the
 * `constants` object.
 *
 * Compression is real when the optional `compression` link feature is selected
 * (miniz); without `vendor/miniz` the encoder emits DEFLATE stored blocks and
 * decompression only accepts stored blocks.
 */

#include "../node_common.h"
#include "zlib_codec.h"

/* `runtime/ext_node/buffer` cross-module helpers. */
int xt_node_is_buffer(xt_value value);
unsigned char *xt_node_buffer_bytes(xt_value value, size_t *outLength);
xt_value xt_node_buffer_new(const unsigned char *data, uint32_t length);

/* -- helpers -------------------------------------------------------------- */

/* Node-shaped throw: an `Error` with the zlib `.code` value. */
static void xt_zlib_throw(xt_zlib_status status) {
  const char *code = "Z_DATA_ERROR";
  const char *message = "invalid compressed data";
  if (status == XT_ZLIB_ERR_MEMORY) {
    code = "ERR_MEMORY";
    message = "out of memory";
  } else if (status == XT_ZLIB_ERR_UNSUPPORTED) {
    code = "Z_DATA_ERROR";
    message = "compressed data needs the 'compression' link feature; run `npm run vendor` in a source checkout";
  } else if (status == XT_ZLIB_ERR_CODEC) {
    code = "Z_DATA_ERROR";
    message = "brotli/zstd codecs are not linked into this binary";
  }
  char text[256];
  snprintf(text, sizeof(text), "Error: %s", message);
  xt_value error = xt_error_from_message(text);
  xt_object_set(error, xt_string_from_cstr("code"), xt_string_from_cstr(code));
  xt_throw(error);
}

static void xt_zlib_throw_type(const char *message) {
  char text[256];
  snprintf(text, sizeof(text), "TypeError: %s", message);
  xt_throw(xt_error_from_message(text));
}

/* Read a zlib input argument as bytes. Strings contribute their UTF-8 bytes,
 * Buffers and typed arrays their raw bytes; `*owned` is malloc'ed when needed. */
static int xt_zlib_input(xt_value value, const unsigned char **data, unsigned char **owned, size_t *length) {
  static const int widths[] = {1, 1, 1, 2, 2, 4, 4, 4, 8};
  *data = NULL;
  *owned = NULL;
  *length = 0;
  if (xt_truthy(xt_is_nullish(value))) return 0;
  if (xt_node_is_buffer(value)) {
    *owned = xt_node_buffer_bytes(value, length);
    *data = *owned;
    return 1;
  }
  if (xt_is_typed_array(value)) {
    int kind = xt_typed_array_kind_of(value);
    if (kind < 0 || kind > 8) return 0;
    uint32_t byteLength = xt_typed_array_length(value) * (uint32_t)widths[kind];
    unsigned char *bytes = (unsigned char *)malloc(byteLength ? byteLength : 1);
    if (!bytes) return 0;
    if (byteLength > 0) {
      xt_array_buffer_copy_bytes_out(xt_typed_array_backing_buffer(value), xt_typed_array_view_offset(value), bytes,
                                     byteLength);
    }
    *owned = bytes;
    *data = bytes;
    *length = byteLength;
    return 1;
  }
  xt_value text = xt_to_string(value);
  const char *chars = xt_string_data(text);
  int32_t count = xt_string_length_value(text);
  if (!chars) return 0;
  *data = (const unsigned char *)chars;
  *length = count > 0 ? (size_t)count : 0;
  return 1;
}

static xt_value xt_zlib_run(xt_zlib_format format, int encode, xt_value input) {
  const unsigned char *data = NULL;
  unsigned char *owned = NULL;
  size_t length = 0;
  if (!xt_zlib_input(input, &data, &owned, &length)) {
    free(owned);
    xt_zlib_throw_type("The \"buffer\" argument must be a string, Buffer or TypedArray");
    return XT_UNDEFINED;
  }
  unsigned char *out = NULL;
  size_t outLength = 0;
  xt_zlib_status status = encode ? xt_zlib_encode(format, data, length, &out, &outLength)
                                 : xt_zlib_decode(format, data, length, &out, &outLength);
  free(owned);
  if (status != XT_ZLIB_OK) {
    free(out);
    xt_zlib_throw(status);
    return XT_UNDEFINED;
  }
  if (outLength > 0xffffffffu) {
    free(out);
    xt_zlib_throw_type("result is too large for a Buffer");
    return XT_UNDEFINED;
  }
  xt_value result = xt_node_buffer_new(out, (uint32_t)outLength);
  free(out);
  return result;
}

/* -- sync API ------------------------------------------------------------- */

xt_value xt_node_deflate_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_ZLIB, 1, xt_arg(argc, argv, 0));
}

xt_value xt_node_inflate_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_ZLIB, 0, xt_arg(argc, argv, 0));
}

xt_value xt_node_deflate_raw_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_RAW, 1, xt_arg(argc, argv, 0));
}

xt_value xt_node_inflate_raw_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_RAW, 0, xt_arg(argc, argv, 0));
}

xt_value xt_node_gzip_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_GZIP, 1, xt_arg(argc, argv, 0));
}

xt_value xt_node_gunzip_sync(int32_t argc, xt_value *argv) {
  return xt_zlib_run(XT_ZLIB_FORMAT_GZIP, 0, xt_arg(argc, argv, 0));
}

/* `unzipSync` accepts either gzip or zlib framing, like Node. */
xt_value xt_node_unzip_sync(int32_t argc, xt_value *argv) {
  const unsigned char *data = NULL;
  unsigned char *owned = NULL;
  size_t length = 0;
  if (!xt_zlib_input(xt_arg(argc, argv, 0), &data, &owned, &length)) {
    free(owned);
    xt_zlib_throw_type("The \"buffer\" argument must be a string, Buffer or TypedArray");
    return XT_UNDEFINED;
  }
  unsigned char *out = NULL;
  size_t outLength = 0;
  xt_zlib_status status = xt_zlib_decode_auto(data, length, &out, &outLength);
  free(owned);
  if (status != XT_ZLIB_OK) {
    free(out);
    xt_zlib_throw(status);
    return XT_UNDEFINED;
  }
  xt_value result = xt_node_buffer_new(out, (uint32_t)outLength);
  free(out);
  return result;
}

/* -- transform descriptors ------------------------------------------------ */

static xt_value xt_zlib_descriptor(const char *kind) {
  xt_value transform = xt_object_new();
  xt_node_set(transform, "_kind", xt_string_from_cstr(kind));
  xt_node_set(transform, "__zlib", XT_TRUE);
  return transform;
}

xt_value xt_node_create_gzip(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("gzip");
}

xt_value xt_node_create_gunzip(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("gunzip");
}

xt_value xt_node_create_deflate(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("deflate");
}

xt_value xt_node_create_inflate(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("inflate");
}

xt_value xt_node_create_deflate_raw(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("deflateRaw");
}

xt_value xt_node_create_inflate_raw(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("inflateRaw");
}

xt_value xt_node_create_unzip(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("unzip");
}

/* Brotli and zstd have no linked codec; the descriptor exists so imports and
 * pipelines compile, and applying it reports a clear error. */
xt_value xt_node_create_brotli_compress(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("brotliCompress");
}

xt_value xt_node_create_brotli_decompress(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("brotliDecompress");
}

xt_value xt_node_create_zstd_compress(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("zstdCompress");
}

xt_value xt_node_create_zstd_decompress(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_zlib_descriptor("zstdDecompress");
}

/* -- zstd stubs (no zstd codec linked) ------------------------------------- */

xt_value xt_node_zstd_compress_sync(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  xt_zlib_throw(XT_ZLIB_ERR_CODEC);
  return XT_UNDEFINED;
}

xt_value xt_node_zstd_decompress_sync(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  xt_zlib_throw(XT_ZLIB_ERR_CODEC);
  return XT_UNDEFINED;
}

/* -- crc32 ---------------------------------------------------------------- */

xt_value xt_node_crc32(int32_t argc, xt_value *argv) {
  const unsigned char *data = NULL;
  unsigned char *owned = NULL;
  size_t length = 0;
  if (!xt_zlib_input(xt_arg(argc, argv, 0), &data, &owned, &length)) {
    free(owned);
    xt_zlib_throw_type("The \"data\" argument must be a string, Buffer or TypedArray");
    return XT_UNDEFINED;
  }
  uint32_t seed = argc > 1 ? (uint32_t)xt_to_number(argv[1]) : 0u;
  uint32_t crc = xt_zlib_crc32(data, length, seed);
  free(owned);
  return xt_number((double)crc);
}

/* -- constants ------------------------------------------------------------ */

xt_value xt_zlib_constants_value(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  xt_value object = xt_object_new();
  xt_node_set(object, "Z_NO_FLUSH", xt_number(0));
  xt_node_set(object, "Z_PARTIAL_FLUSH", xt_number(1));
  xt_node_set(object, "Z_SYNC_FLUSH", xt_number(2));
  xt_node_set(object, "Z_FULL_FLUSH", xt_number(3));
  xt_node_set(object, "Z_FINISH", xt_number(4));
  xt_node_set(object, "Z_BLOCK", xt_number(5));
  xt_node_set(object, "Z_TREES", xt_number(6));
  xt_node_set(object, "Z_OK", xt_number(0));
  xt_node_set(object, "Z_STREAM_END", xt_number(1));
  xt_node_set(object, "Z_NEED_DICT", xt_number(2));
  xt_node_set(object, "Z_ERRNO", xt_number(-1));
  xt_node_set(object, "Z_STREAM_ERROR", xt_number(-2));
  xt_node_set(object, "Z_DATA_ERROR", xt_number(-3));
  xt_node_set(object, "Z_MEM_ERROR", xt_number(-4));
  xt_node_set(object, "Z_BUF_ERROR", xt_number(-5));
  xt_node_set(object, "Z_VERSION_ERROR", xt_number(-6));
  xt_node_set(object, "Z_DEFAULT_COMPRESSION", xt_number(-1));
  xt_node_set(object, "Z_DEFAULT_STRATEGY", xt_number(0));
  xt_node_set(object, "Z_DEFAULT_WINDOWBITS", xt_number(15));
  xt_node_set(object, "Z_BINARY", xt_number(0));
  xt_node_set(object, "Z_TEXT", xt_number(1));
  xt_node_set(object, "Z_UNKNOWN", xt_number(2));
  return object;
}

xt_value xt_zlib_default_windowbits_value(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_number(15);
}
