/*
 * xbintsc `compression` link feature — registration bridge.
 *
 * The miniz DEFLATE implementation is only compiled and linked when the
 * `compression` feature is active. This tiny C unit installs the miniz-backed
 * raw-DEFLATE compress/inflate functions into the always-linked `zlib` module
 * before `main` runs; without it `zlib.deflateRawSync` falls back to DEFLATE
 * stored (uncompressed) blocks.
 */

#include "miniz/miniz.h"

extern void xt_zlib_register_compression(
    unsigned char *(*compress_fn)(const unsigned char *data, size_t length, size_t *out_length),
    unsigned char *(*inflate_fn)(const unsigned char *data, size_t length, size_t *out_length));

static unsigned char *bridge_compress_raw(const unsigned char *data, size_t length, size_t *out_length) {
  size_t out_len = 0;
  void *out = tdefl_compress_mem_to_heap(data, length, &out_len, TDEFL_DEFAULT_MAX_PROBES);
  *out_length = out_len;
  return (unsigned char *)out;
}

static unsigned char *bridge_inflate_raw(const unsigned char *data, size_t length, size_t *out_length) {
  size_t out_len = 0;
  void *out = tinfl_decompress_mem_to_heap(data, length, &out_len, 0 /* raw deflate */);
  if (out == NULL && out_len == 0) {
    /* A valid stream may decompress to zero bytes, which the heap helper
     * reports as a NULL buffer. Probe the stream once so an empty payload is
     * not mistaken for corrupt input. */
    mz_uint8 probe = 0;
    size_t probe_len = tinfl_decompress_mem_to_mem(&probe, 1, data, length, 0);
    if (probe_len == TINFL_DECOMPRESS_MEM_TO_MEM_FAILED) {
      *out_length = 0;
      return NULL;
    }
    out = malloc(1);
    *out_length = 0;
    return (unsigned char *)out;
  }
  *out_length = out_len;
  return (unsigned char *)out;
}

#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor)) static void xt_zlib_compression_register(void) {
  xt_zlib_register_compression(bridge_compress_raw, bridge_inflate_raw);
}
#elif defined(_MSC_VER)
void xt_zlib_compression_register(void);
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (*const xt_zlib_compression_register_ctor)(void) =
    xt_zlib_compression_register;
void xt_zlib_compression_register(void) {
  xt_zlib_register_compression(bridge_compress_raw, bridge_inflate_raw);
}
#endif
