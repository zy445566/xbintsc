/*
 * The zlib/gzip/raw-DEFLATE codec for `node:zlib`.
 *
 * Compression uses miniz when the `compression` link feature installed its
 * functions (`compression_bridge.c`); the encoder otherwise emits DEFLATE
 * stored blocks, which every gzip/zlib reader accepts but which does not shrink
 * the payload. Decompression of *compressed* input needs miniz: the fallback can
 * only read stored blocks, so a checkout without `vendor/miniz` reports
 * `XT_ZLIB_ERR_UNSUPPORTED` instead of returning corrupt data.
 *
 * Gzip (RFC 1952) and zlib (RFC 1950) framing, checksums and header validation
 * live here too, so the sync API, the `create*()` transforms and the
 * `stream/promises` pipeline all share one implementation.
 */

#include "../node_common.h"
#include "zlib_codec.h"

/* -- backend registration ------------------------------------------------- */

static xt_zlib_compress_fn xt_zlib_compress_backend = NULL;
static xt_zlib_inflate_fn xt_zlib_inflate_backend = NULL;

void xt_zlib_register_compression(xt_zlib_compress_fn compress_fn, xt_zlib_inflate_fn inflate_fn) {
  xt_zlib_compress_backend = compress_fn;
  xt_zlib_inflate_backend = inflate_fn;
}

/* -- checksums ------------------------------------------------------------ */

static uint32_t xt_zlib_crc32_table[256];
static int xt_zlib_crc32_ready = 0;

static void xt_zlib_crc32_init(void) {
  if (xt_zlib_crc32_ready) return;
  for (uint32_t i = 0; i < 256; i++) {
    uint32_t c = i;
    for (int bit = 0; bit < 8; bit++) c = (c & 1u) ? (0xedb88320u ^ (c >> 1)) : (c >> 1);
    xt_zlib_crc32_table[i] = c;
  }
  xt_zlib_crc32_ready = 1;
}

uint32_t xt_zlib_crc32(const unsigned char *data, size_t length, uint32_t seed) {
  xt_zlib_crc32_init();
  uint32_t crc = seed ^ 0xffffffffu;
  for (size_t i = 0; i < length; i++) crc = xt_zlib_crc32_table[(crc ^ data[i]) & 0xffu] ^ (crc >> 8);
  return crc ^ 0xffffffffu;
}

static uint32_t xt_zlib_adler32(const unsigned char *data, size_t length) {
  uint32_t a = 1, b = 0;
  for (size_t i = 0; i < length; i++) {
    a = (a + data[i]) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

/* -- byte helpers --------------------------------------------------------- */

static void xt_zlib_write_le32(unsigned char *out, uint32_t value) {
  out[0] = (unsigned char)(value & 0xffu);
  out[1] = (unsigned char)((value >> 8) & 0xffu);
  out[2] = (unsigned char)((value >> 16) & 0xffu);
  out[3] = (unsigned char)((value >> 24) & 0xffu);
}

static uint32_t xt_zlib_read_le32(const unsigned char *in) {
  return (uint32_t)in[0] | ((uint32_t)in[1] << 8) | ((uint32_t)in[2] << 16) | ((uint32_t)in[3] << 24);
}

static uint32_t xt_zlib_read_be32(const unsigned char *in) {
  return ((uint32_t)in[0] << 24) | ((uint32_t)in[1] << 16) | ((uint32_t)in[2] << 8) | (uint32_t)in[3];
}

/* -- DEFLATE stored blocks (fallback and the no-miniz decoder) ------------ */

static xt_zlib_status xt_zlib_encode_stored(const unsigned char *data, size_t length, unsigned char **out,
                                            size_t *outLength) {
  size_t blocks = length / 65535 + 1;
  size_t capacity = length + blocks * 5;
  unsigned char *buffer = (unsigned char *)malloc(capacity ? capacity : 1);
  if (!buffer) return XT_ZLIB_ERR_MEMORY;
  size_t pos = 0, offset = 0;
  do {
    size_t chunk = length - offset;
    if (chunk > 65535) chunk = 65535;
    int final = offset + chunk >= length;
    buffer[pos++] = (unsigned char)(final ? 0x01 : 0x00); /* BFINAL, BTYPE=00 */
    buffer[pos++] = (unsigned char)(chunk & 0xffu);
    buffer[pos++] = (unsigned char)((chunk >> 8) & 0xffu);
    uint16_t inverse = (uint16_t)~chunk;
    buffer[pos++] = (unsigned char)(inverse & 0xffu);
    buffer[pos++] = (unsigned char)((inverse >> 8) & 0xffu);
    if (chunk > 0) memcpy(buffer + pos, data + offset, chunk);
    pos += chunk;
    offset += chunk;
  } while (offset < length);
  *out = buffer;
  *outLength = pos;
  return XT_ZLIB_OK;
}

/* Decode raw DEFLATE made only of stored blocks; a compressed block reports
 * that miniz is required rather than failing as corrupt data. */
static xt_zlib_status xt_zlib_decode_stored(const unsigned char *data, size_t length, unsigned char **out,
                                            size_t *outLength) {
  size_t pos = 0;
  unsigned char *buffer = NULL;
  size_t used = 0, capacity = 0;
  for (;;) {
    if (pos + 5 > length) {
      free(buffer);
      return XT_ZLIB_ERR_DATA;
    }
    int final = data[pos] & 1;
    int type = (data[pos] >> 1) & 3;
    if (type != 0) {
      free(buffer);
      return XT_ZLIB_ERR_UNSUPPORTED;
    }
    uint16_t chunk = (uint16_t)(data[pos + 1] | (data[pos + 2] << 8));
    uint16_t inverse = (uint16_t)(data[pos + 3] | (data[pos + 4] << 8));
    if ((uint16_t)~chunk != inverse) {
      free(buffer);
      return XT_ZLIB_ERR_DATA;
    }
    pos += 5;
    if (pos + chunk > length) {
      free(buffer);
      return XT_ZLIB_ERR_DATA;
    }
    if (used + chunk > capacity) {
      size_t grown = capacity ? capacity * 2 : 256;
      while (grown < used + chunk) grown *= 2;
      unsigned char *resized = (unsigned char *)realloc(buffer, grown);
      if (!resized) {
        free(buffer);
        return XT_ZLIB_ERR_MEMORY;
      }
      buffer = resized;
      capacity = grown;
    }
    if (chunk > 0) memcpy(buffer + used, data + pos, chunk);
    used += chunk;
    pos += chunk;
    if (final) break;
  }
  *out = buffer;
  *outLength = used;
  return XT_ZLIB_OK;
}

static xt_zlib_status xt_zlib_decode_raw(const unsigned char *data, size_t length, unsigned char **out,
                                         size_t *outLength) {
  if (xt_zlib_inflate_backend == NULL) return xt_zlib_decode_stored(data, length, out, outLength);
  size_t produced = 0;
  unsigned char *bytes = xt_zlib_inflate_backend(data, length, &produced);
  if (!bytes) return XT_ZLIB_ERR_DATA;
  *out = bytes;
  *outLength = produced;
  return XT_ZLIB_OK;
}

static xt_zlib_status xt_zlib_encode_raw(const unsigned char *data, size_t length, unsigned char **out,
                                         size_t *outLength) {
  if (xt_zlib_compress_backend == NULL) return xt_zlib_encode_stored(data, length, out, outLength);
  size_t produced = 0;
  unsigned char *bytes = xt_zlib_compress_backend(data, length, &produced);
  if (!bytes) return XT_ZLIB_ERR_MEMORY;
  *out = bytes;
  *outLength = produced;
  return XT_ZLIB_OK;
}

/* -- framing -------------------------------------------------------------- */

/* gzip header: ID1 ID2 CM FLG MTIME(4) XFL OS. FLG=0, XFL=0, OS=255 (unknown). */
static const unsigned char xt_zlib_gzip_header[10] = {0x1f, 0x8b, 0x08, 0x00, 0x00, 0x00,
                                                      0x00, 0x00, 0x00, 0xff};

/* zlib header for a 32 KiB window at the default compression level. */
static const unsigned char xt_zlib_zlib_header[2] = {0x78, 0x9c};

static xt_zlib_status xt_zlib_wrap(xt_zlib_format format, const unsigned char *raw, size_t rawLength,
                                   const unsigned char *original, size_t originalLength, unsigned char **out,
                                   size_t *outLength) {
  if (format == XT_ZLIB_FORMAT_RAW) {
    *out = (unsigned char *)raw;
    *outLength = rawLength;
    return XT_ZLIB_OK;
  }
  size_t headerLength = format == XT_ZLIB_FORMAT_GZIP ? sizeof(xt_zlib_gzip_header) : sizeof(xt_zlib_zlib_header);
  size_t trailerLength = format == XT_ZLIB_FORMAT_GZIP ? 8 : 4;
  unsigned char *buffer = (unsigned char *)malloc(headerLength + rawLength + trailerLength);
  if (!buffer) {
    free((void *)raw);
    return XT_ZLIB_ERR_MEMORY;
  }
  memcpy(buffer, format == XT_ZLIB_FORMAT_GZIP ? xt_zlib_gzip_header : xt_zlib_zlib_header, headerLength);
  if (rawLength > 0) memcpy(buffer + headerLength, raw, rawLength);
  free((void *)raw);
  unsigned char *trailer = buffer + headerLength + rawLength;
  if (format == XT_ZLIB_FORMAT_GZIP) {
    xt_zlib_write_le32(trailer, xt_zlib_crc32(original, originalLength, 0));
    xt_zlib_write_le32(trailer + 4, (uint32_t)originalLength);
  } else {
    uint32_t adler = xt_zlib_adler32(original, originalLength);
    trailer[0] = (unsigned char)(adler >> 24);
    trailer[1] = (unsigned char)(adler >> 16);
    trailer[2] = (unsigned char)(adler >> 8);
    trailer[3] = (unsigned char)adler;
  }
  *out = buffer;
  *outLength = headerLength + rawLength + trailerLength;
  return XT_ZLIB_OK;
}

xt_zlib_status xt_zlib_encode(xt_zlib_format format, const unsigned char *data, size_t length, unsigned char **out,
                              size_t *outLength) {
  unsigned char *raw = NULL;
  size_t rawLength = 0;
  xt_zlib_status status = xt_zlib_encode_raw(data, length, &raw, &rawLength);
  if (status != XT_ZLIB_OK) return status;
  return xt_zlib_wrap(format, raw, rawLength, data, length, out, outLength);
}

/* -- decoding ------------------------------------------------------------- */

static xt_zlib_status xt_zlib_decode_zlib(const unsigned char *data, size_t length, unsigned char **out,
                                         size_t *outLength) {
  if (length < 6) return XT_ZLIB_ERR_DATA;
  if ((data[0] & 0x0fu) != 8) return XT_ZLIB_ERR_DATA;                 /* CM must be DEFLATE */
  if ((data[0] >> 4) > 7) return XT_ZLIB_ERR_DATA;                     /* window > 32 KiB */
  if ((((uint32_t)data[0] << 8) | data[1]) % 31u != 0) return XT_ZLIB_ERR_DATA;
  if (data[1] & 0x20u) return XT_ZLIB_ERR_DATA;                        /* preset dictionary unsupported */
  xt_zlib_status status = xt_zlib_decode_raw(data + 2, length - 6, out, outLength);
  if (status != XT_ZLIB_OK) return status;
  uint32_t expected = xt_zlib_read_be32(data + length - 4);
  if (xt_zlib_adler32(*out, *outLength) != expected) {
    free(*out);
    *out = NULL;
    *outLength = 0;
    return XT_ZLIB_ERR_DATA;
  }
  return XT_ZLIB_OK;
}

static xt_zlib_status xt_zlib_decode_gzip(const unsigned char *data, size_t length, unsigned char **out,
                                          size_t *outLength) {
  if (length < 18) return XT_ZLIB_ERR_DATA;
  if (data[0] != 0x1f || data[1] != 0x8b) return XT_ZLIB_ERR_DATA;
  if (data[2] != 8) return XT_ZLIB_ERR_DATA; /* CM: deflate */
  unsigned char flags = data[3];
  if (flags & 0xe0u) return XT_ZLIB_ERR_DATA; /* reserved bits must be zero */
  size_t pos = 10;
  if (flags & 0x04u) { /* FEXTRA */
    if (pos + 2 > length) return XT_ZLIB_ERR_DATA;
    size_t extra = (size_t)data[pos] | ((size_t)data[pos + 1] << 8);
    pos += 2;
    if (pos + extra > length) return XT_ZLIB_ERR_DATA;
    pos += extra;
  }
  for (int field = 0; field < 2; field++) { /* FNAME, FCOMMENT: NUL-terminated */
    unsigned char bit = field == 0 ? 0x08u : 0x10u;
    if (!(flags & bit)) continue;
    while (pos < length && data[pos] != 0) pos++;
    if (pos >= length) return XT_ZLIB_ERR_DATA;
    pos++;
  }
  if (flags & 0x02u) { /* FHCRC */
    pos += 2;
    if (pos > length) return XT_ZLIB_ERR_DATA;
  }
  if (pos + 8 > length) return XT_ZLIB_ERR_DATA;
  xt_zlib_status status = xt_zlib_decode_raw(data + pos, length - pos - 8, out, outLength);
  if (status != XT_ZLIB_OK) return status;
  uint32_t expectedCrc = xt_zlib_read_le32(data + length - 8);
  uint32_t expectedSize = xt_zlib_read_le32(data + length - 4);
  if (xt_zlib_crc32(*out, *outLength, 0) != expectedCrc || (uint32_t)*outLength != expectedSize) {
    free(*out);
    *out = NULL;
    *outLength = 0;
    return XT_ZLIB_ERR_DATA;
  }
  return XT_ZLIB_OK;
}

xt_zlib_status xt_zlib_decode(xt_zlib_format format, const unsigned char *data, size_t length, unsigned char **out,
                              size_t *outLength) {
  if (format == XT_ZLIB_FORMAT_GZIP) return xt_zlib_decode_gzip(data, length, out, outLength);
  if (format == XT_ZLIB_FORMAT_ZLIB) return xt_zlib_decode_zlib(data, length, out, outLength);
  return xt_zlib_decode_raw(data, length, out, outLength);
}

xt_zlib_status xt_zlib_decode_auto(const unsigned char *data, size_t length, unsigned char **out, size_t *outLength) {
  if (length >= 2 && data[0] == 0x1f && data[1] == 0x8b) return xt_zlib_decode_gzip(data, length, out, outLength);
  return xt_zlib_decode_zlib(data, length, out, outLength);
}

/* -- transform descriptors ------------------------------------------------- */

xt_zlib_status xt_zlib_apply_transform(xt_value transform, const unsigned char *data, size_t length,
                                       unsigned char **out, size_t *outLength) {
  if (!XT_IS_OBJECT(transform)) return XT_ZLIB_ERR_DATA;
  xt_value kindValue = xt_node_get(transform, "_kind");
  const char *kind = XT_IS_STRING(kindValue) ? xt_string_data(kindValue) : NULL;
  if (!kind) return XT_ZLIB_ERR_DATA;
  if (strcmp(kind, "gzip") == 0) return xt_zlib_encode(XT_ZLIB_FORMAT_GZIP, data, length, out, outLength);
  if (strcmp(kind, "gunzip") == 0) return xt_zlib_decode(XT_ZLIB_FORMAT_GZIP, data, length, out, outLength);
  if (strcmp(kind, "deflate") == 0) return xt_zlib_encode(XT_ZLIB_FORMAT_ZLIB, data, length, out, outLength);
  if (strcmp(kind, "inflate") == 0) return xt_zlib_decode(XT_ZLIB_FORMAT_ZLIB, data, length, out, outLength);
  if (strcmp(kind, "deflateRaw") == 0) return xt_zlib_encode(XT_ZLIB_FORMAT_RAW, data, length, out, outLength);
  if (strcmp(kind, "inflateRaw") == 0) return xt_zlib_decode(XT_ZLIB_FORMAT_RAW, data, length, out, outLength);
  if (strcmp(kind, "unzip") == 0) return xt_zlib_decode_auto(data, length, out, outLength);
  if (strcmp(kind, "brotliCompress") == 0 || strcmp(kind, "brotliDecompress") == 0) return XT_ZLIB_ERR_CODEC;
  if (strcmp(kind, "zstdCompress") == 0 || strcmp(kind, "zstdDecompress") == 0) return XT_ZLIB_ERR_CODEC;
  return XT_ZLIB_ERR_DATA;
}
