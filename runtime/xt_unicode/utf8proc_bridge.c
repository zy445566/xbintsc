/*
 * xbintsc `unicode` link feature — utf8proc registration bridge.
 *
 * Normalization is the only thing xbintsc needs from utf8proc, so the feature
 * compiles just `utf8proc.c` (which includes its generated data) plus this
 * translation unit. The constructor installs the backend into the always-linked
 * core runtime; without the feature `String.prototype.normalize` throws a clear
 * `--feature unicode` error instead of silently doing nothing.
 *
 * JavaScript strings are stored as WTF-8: a lone surrogate half is a
 * three-byte sequence (`ED A0..BF xx`) that strict UTF-8 rejects. utf8proc
 * would fail the whole input, so the bridge normalizes the valid UTF-8 runs
 * around each surrogate and copies the surrogate bytes unchanged. A surrogate
 * has no decomposition and combining class 0, so it is a starter: canonical
 * ordering and composition cannot cross it, and splitting there is exact.
 */

#include "rt_internal.h"
#include "utf8proc/utf8proc.h"

#include <stdlib.h>
#include <string.h>

static int xt_utf8proc_is_wtf8_surrogate(const unsigned char *bytes, size_t remaining) {
  return remaining >= 3 && bytes[0] == 0xED && bytes[1] >= 0xA0 && bytes[1] <= 0xBF &&
         bytes[2] >= 0x80 && bytes[2] <= 0xBF;
}

static int xt_utf8proc_append(char **buffer, size_t *length, size_t *capacity, const char *data,
                              size_t count) {
  if (count == 0) return 1;
  if (*length + count + 1 > *capacity) {
    size_t next = *capacity == 0 ? count + 1 : *capacity;
    while (next < *length + count + 1) next *= 2;
    char *grown = (char *)realloc(*buffer, next);
    if (!grown) return 0;
    *buffer = grown;
    *capacity = next;
  }
  memcpy(*buffer + *length, data, count);
  *length += count;
  (*buffer)[*length] = '\0';
  return 1;
}

static int xt_utf8proc_map_segment(const char *input, size_t length, int form, char **output,
                                   size_t *output_length) {
  utf8proc_int32_t options = UTF8PROC_STABLE;
  switch (form) {
    case 0: /* NFC */
      options |= UTF8PROC_COMPOSE;
      break;
    case 1: /* NFD */
      options |= UTF8PROC_DECOMPOSE;
      break;
    case 2: /* NFKC */
      options |= UTF8PROC_COMPOSE | UTF8PROC_COMPAT;
      break;
    case 3: /* NFKD */
      options |= UTF8PROC_DECOMPOSE | UTF8PROC_COMPAT;
      break;
    default:
      return 0;
  }
  utf8proc_uint8_t *mapped = NULL;
  utf8proc_ssize_t result =
      utf8proc_map((const utf8proc_uint8_t *)input, (utf8proc_ssize_t)length, &mapped, options);
  if (result < 0) {
    free(mapped);
    return 0;
  }
  *output = (char *)mapped;
  *output_length = (size_t)result;
  return 1;
}

static int xt_utf8proc_normalize(const char *input, size_t length, int form, char **output,
                                 size_t *output_length) {
  const unsigned char *bytes = (const unsigned char *)input;
  int has_surrogate = 0;
  for (size_t i = 0; i + 2 < length; i++) {
    if (xt_utf8proc_is_wtf8_surrogate(bytes + i, length - i)) {
      has_surrogate = 1;
      break;
    }
  }
  if (!has_surrogate) return xt_utf8proc_map_segment(input, length, form, output, output_length);

  char *buffer = NULL;
  size_t used = 0;
  size_t capacity = 0;
  size_t start = 0;
  size_t cursor = 0;
  while (cursor < length) {
    if (!xt_utf8proc_is_wtf8_surrogate(bytes + cursor, length - cursor)) {
      cursor++;
      continue;
    }
    if (cursor > start) {
      char *mapped = NULL;
      size_t mapped_length = 0;
      if (!xt_utf8proc_map_segment(input + start, cursor - start, form, &mapped, &mapped_length)) {
        free(buffer);
        return 0;
      }
      int ok = xt_utf8proc_append(&buffer, &used, &capacity, mapped, mapped_length);
      free(mapped);
      if (!ok) {
        free(buffer);
        return 0;
      }
    }
    if (!xt_utf8proc_append(&buffer, &used, &capacity, input + cursor, 3)) {
      free(buffer);
      return 0;
    }
    cursor += 3;
    start = cursor;
  }
  if (start < length) {
    char *mapped = NULL;
    size_t mapped_length = 0;
    if (!xt_utf8proc_map_segment(input + start, length - start, form, &mapped, &mapped_length)) {
      free(buffer);
      return 0;
    }
    int ok = xt_utf8proc_append(&buffer, &used, &capacity, mapped, mapped_length);
    free(mapped);
    if (!ok) {
      free(buffer);
      return 0;
    }
  }
  if (buffer == NULL) {
    buffer = (char *)malloc(1);
    if (!buffer) return 0;
    buffer[0] = '\0';
  }
  *output = buffer;
  *output_length = used;
  return 1;
}

/* Same constructor idiom as the other optional features: clang (including
 * clang targeting Windows) lowers the attribute to a CRT initializer; cl.exe
 * needs the explicit `.CRT$XCU` entry. */
#if defined(__GNUC__) || defined(__clang__)
__attribute__((constructor)) static void xt_unicode_utf8proc_register(void) {
  xt_unicode_register_normalize(xt_utf8proc_normalize);
}
#elif defined(_MSC_VER)
void xt_unicode_utf8proc_register(void);
#pragma section(".CRT$XCU", read)
__declspec(allocate(".CRT$XCU")) static void (*const xt_unicode_utf8proc_register_ctor)(void) =
    xt_unicode_utf8proc_register;
void xt_unicode_utf8proc_register(void) { xt_unicode_register_normalize(xt_utf8proc_normalize); }
#endif
