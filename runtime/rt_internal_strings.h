/*
 * xbintsc runtime — strings: the representation, UTF-8/UTF-16 helpers and
 * number formatting.
 *
 * Included by `rt_internal.h` after the heap header. This is where the runtime's
 * text model lives; the JavaScript-visible functions (`String.prototype.*`,
 * `JSON`, the `console` renderer) are built on these helpers.
 *
 * A string is either *flat* or a *cons* node, and its length is stored in three
 * units at once: raw UTF-8 bytes, UTF-16 code units (what JavaScript observes)
 * and Unicode code points (what `for...of` walks).
 */

#ifndef XT_RT_INTERNAL_STRINGS_H
#define XT_RT_INTERNAL_STRINGS_H

/* A string is either *flat* (`flat` points at `capacity` bytes, the last one
 * NUL) or a *cons* node (`flat == NULL`, `left`/`right` name the operands).
 * `length` is the raw UTF-8 byte length; `utf16_length` (cached, 0 means
 * "not computed yet" and is also the length of the empty string) is the same
 * text measured in UTF-16 code units, which is what JavaScript observes.
 * `code_point_count` is the number of Unicode scalar values (used by
 * `for...of` and `Array.from`). `xt_string_bytes` turns a cons node into a flat
 * one in place; treat the result as immutable and never write through a pointer
 * obtained from it. */
struct xt_string_index;
typedef struct xt_string {
  xt_header header;
  uint32_t length;
  uint32_t utf16_length;
  uint32_t code_point_count;
  uint32_t capacity;
  char *flat;
  struct xt_string *left;
  struct xt_string *right;
  /* Lazily built UTF-16/code-point index for non-ASCII strings. */
  struct xt_string_index *index;
} xt_string;

/* String allocation and access (xt_values.c). */
xt_string *xt_string_alloc(size_t length);
xt_string *xt_as_string(xt_value value);
int32_t xt_string_length(xt_string *s);
int xt_string_equals(xt_string *a, xt_string *b);
/* Contiguous UTF-8 bytes of a string, flattening a cons node in place on first
 * use. The result is NUL-terminated at `s->length`; never write through it. */
const char *xt_string_bytes(xt_string *s);

/* UTF-8 <-> UTF-16 helpers (xt_values/utf16.inc). Decoding accepts WTF-8, so
 * lone surrogate halves produced by indexing survive a round trip. */
uint32_t xt_utf8_decode(const char *data, size_t length, size_t *width);
size_t xt_utf8_encode(uint32_t code, char *out);
uint32_t xt_utf8_utf16_length(const char *data, size_t length);
/* Unicode normalization backend, installed by the optional `unicode` link
 * feature (vendored utf8proc). `form` is 0..3 for NFC/NFD/NFKC/NFKD; on success
 * the backend stores a malloc'ed UTF-8 result the caller frees. */
typedef int (*xt_unicode_normalize_fn)(const char *input, size_t length, int form, char **output,
                                       size_t *output_length);
void xt_unicode_register_normalize(xt_unicode_normalize_fn backend);
void xt_utf8_measure(const char *data, size_t length, uint32_t *units, uint32_t *points);
/* Combine an adjacent WTF-8 high/low surrogate pair into one four-byte
 * sequence, in place. Returns the resulting byte length. */
size_t xt_utf8_normalize_surrogates(char *data, size_t length);

/* Publish a manually filled buffer (`xt_string_alloc` + `xt_string_mutable`):
 * normalises surrogate pairs, records the byte length and caches the UTF-16 and
 * code-point counts. */
void xt_string_finish(xt_string *s);
uint32_t xt_string_utf16_length(xt_string *s);
uint32_t xt_string_code_point_count(xt_string *s);
/* Drop a cached UTF-16/code-point index (after flattening or on GC sweep). */
void xt_string_index_free(xt_string *s);
/* UTF-16 code unit at `index`, or -1 when out of range. */
int32_t xt_string_code_unit(xt_string *s, int32_t index);
/* Unicode code point beginning at UTF-16 index `index` (combining a surrogate
 * pair), or -1 when out of range. */
int32_t xt_string_code_point_at(xt_string *s, int32_t index);
/* A one-code-unit string (a lone surrogate when `index` points into a pair). */
xt_value xt_string_unit_value(xt_string *s, int32_t index);
xt_value xt_string_from_code_point(uint32_t code);
xt_value xt_string_from_units(const uint16_t *units, size_t count);
/* Copy UTF-16 range [start, end), splitting a surrogate pair when needed. */
xt_value xt_string_slice_units(xt_string *s, int32_t start, int32_t end);
/* Byte offset / UTF-16 index conversions; both clamp to the string bounds. */
int32_t xt_string_byte_offset(xt_string *s, int32_t unit_index);
int32_t xt_string_unit_offset(xt_string *s, int32_t byte_offset);
/* True when `unit_index` sits on a code-point boundary (not between the two
 * halves of a surrogate pair). */
int xt_string_is_boundary(xt_string *s, int32_t unit_index);
/* The `index`-th Unicode code point (for `for...of` and `Array.from`). */
xt_value xt_string_code_point_value(xt_string *s, int32_t index);
/* Mutable bytes of a string just created with `xt_string_alloc` (never a cons
 * node). Used by the constructors that fill a buffer before publishing it. */
char *xt_string_mutable(xt_string *s);

/* ECMAScript number formatting (xt_values.c). */
void xt_number_to_js_string(double d, char *buffer, size_t size);
void xt_number_to_exponential(double d, int precision, char *buffer, size_t size);
void xt_number_to_precision(double d, int precision, char *buffer, size_t size);
void xt_number_to_fixed(double d, int precision, char *buffer, size_t size);

#endif /* XT_RT_INTERNAL_STRINGS_H */
