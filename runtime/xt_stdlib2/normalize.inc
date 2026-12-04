/* -- Unicode normalization (`String.prototype.normalize`) ------------------ */

/*
 * NFC/NFD/NFKC/NFKD over the runtime's UTF-8 strings.
 *
 * The data tables in `xt_unicode_norm_data.h` are generated from the Unicode
 * Character Database by `scripts/gen-unicode-normalization.ts`; Hangul
 * syllables are decomposed and composed algorithmically instead of through the
 * tables. Lone surrogate halves (stored as WTF-8) have no decomposition, no
 * combining class and never compose, so they pass through unchanged — which is
 * what JavaScript does with an unpaired surrogate.
 *
 * The implementation follows UAX #15: recursive decomposition, canonical
 * ordering by combining class, then canonical composition. The decomposition
 * tables store direct mappings only, so recursion happens here.
 */

#include "xt_unicode_norm_data.h"

#define XT_NORM_DECOMPOSITION_COUNT (sizeof(XT_NORM_DECOMPOSITIONS) / sizeof(XT_NORM_DECOMPOSITIONS[0]))
#define XT_NORM_COMBINING_COUNT (sizeof(XT_NORM_COMBINING_CLASSES) / sizeof(XT_NORM_COMBINING_CLASSES[0]))
#define XT_NORM_COMPOSITION_COUNT (sizeof(XT_NORM_COMPOSITIONS) / sizeof(XT_NORM_COMPOSITIONS[0]))

/* Hangul constants from UAX #15, section 3.12. */
#define XT_HANGUL_SBASE 0xAC00
#define XT_HANGUL_LBASE 0x1100
#define XT_HANGUL_VBASE 0x1161
#define XT_HANGUL_TBASE 0x11A7
#define XT_HANGUL_LCOUNT 19
#define XT_HANGUL_VCOUNT 21
#define XT_HANGUL_TCOUNT 28
#define XT_HANGUL_NCOUNT (XT_HANGUL_VCOUNT * XT_HANGUL_TCOUNT)
#define XT_HANGUL_SCOUNT (XT_HANGUL_LCOUNT * XT_HANGUL_NCOUNT)

enum {
  XT_NORMALIZE_NFC = 0,
  XT_NORMALIZE_NFD = 1,
  XT_NORMALIZE_NFKC = 2,
  XT_NORMALIZE_NFKD = 3,
};

typedef struct {
  uint32_t *items;
  size_t length;
  size_t capacity;
} xt_norm_buffer;

static const xt_norm_decomposition *xt_norm_decomposition_for(uint32_t code) {
  size_t low = 0;
  size_t high = XT_NORM_DECOMPOSITION_COUNT;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    uint32_t value = XT_NORM_DECOMPOSITIONS[middle].code;
    if (value < code) {
      low = middle + 1;
    } else if (value > code) {
      high = middle;
    } else {
      return &XT_NORM_DECOMPOSITIONS[middle];
    }
  }
  return NULL;
}

static uint8_t xt_norm_class_of(uint32_t code) {
  size_t low = 0;
  size_t high = XT_NORM_COMBINING_COUNT;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    uint32_t value = XT_NORM_COMBINING_CLASSES[middle].code;
    if (value < code) {
      low = middle + 1;
    } else if (value > code) {
      high = middle;
    } else {
      return XT_NORM_COMBINING_CLASSES[middle].combining_class;
    }
  }
  return 0;
}

static int xt_norm_hangul_decompose(uint32_t code, uint32_t parts[3]) {
  if (code < XT_HANGUL_SBASE || code >= XT_HANGUL_SBASE + XT_HANGUL_SCOUNT) return 0;
  uint32_t index = code - XT_HANGUL_SBASE;
  parts[0] = XT_HANGUL_LBASE + index / XT_HANGUL_NCOUNT;
  parts[1] = XT_HANGUL_VBASE + (index % XT_HANGUL_NCOUNT) / XT_HANGUL_TCOUNT;
  uint32_t trailing = index % XT_HANGUL_TCOUNT;
  if (trailing == 0) return 2;
  parts[2] = XT_HANGUL_TBASE + trailing;
  return 3;
}

static int xt_norm_hangul_is_l(uint32_t code) {
  return code >= XT_HANGUL_LBASE && code < XT_HANGUL_LBASE + XT_HANGUL_LCOUNT;
}

static int xt_norm_hangul_is_v(uint32_t code) {
  return code >= XT_HANGUL_VBASE && code < XT_HANGUL_VBASE + XT_HANGUL_VCOUNT;
}

static int xt_norm_hangul_is_t(uint32_t code) {
  return code > XT_HANGUL_TBASE && code < XT_HANGUL_TBASE + XT_HANGUL_TCOUNT;
}

/* Primary composite for `first + second`, or 0 when the pair does not compose. */
static uint32_t xt_norm_compose_pair(uint32_t first, uint32_t second) {
  if (xt_norm_hangul_is_l(first) && xt_norm_hangul_is_v(second)) {
    uint32_t lindex = first - XT_HANGUL_LBASE;
    uint32_t vindex = second - XT_HANGUL_VBASE;
    return XT_HANGUL_SBASE + (lindex * XT_HANGUL_VCOUNT + vindex) * XT_HANGUL_TCOUNT;
  }
  if (first >= XT_HANGUL_SBASE && first < XT_HANGUL_SBASE + XT_HANGUL_SCOUNT &&
      (first - XT_HANGUL_SBASE) % XT_HANGUL_TCOUNT == 0 && xt_norm_hangul_is_t(second)) {
    return first + (second - XT_HANGUL_TBASE);
  }
  uint64_t key = ((uint64_t)first << 21) | second;
  size_t low = 0;
  size_t high = XT_NORM_COMPOSITION_COUNT;
  while (low < high) {
    size_t middle = low + (high - low) / 2;
    uint64_t value = ((uint64_t)XT_NORM_COMPOSITIONS[middle].first << 21) | XT_NORM_COMPOSITIONS[middle].second;
    if (value < key) {
      low = middle + 1;
    } else if (value > key) {
      high = middle;
    } else {
      return XT_NORM_COMPOSITIONS[middle].composite;
    }
  }
  return 0;
}

static void xt_norm_buffer_push(xt_norm_buffer *buffer, uint32_t code) {
  if (buffer->length == buffer->capacity) {
    buffer->capacity = buffer->capacity == 0 ? 16 : buffer->capacity * 2;
    buffer->items = (uint32_t *)realloc(buffer->items, buffer->capacity * sizeof(uint32_t));
    if (!buffer->items) abort();
  }
  buffer->items[buffer->length++] = code;
}

static void xt_norm_decompose_code(uint32_t code, int compatibility, xt_norm_buffer *buffer, int depth) {
  uint32_t hangul[3];
  int hangul_length = xt_norm_hangul_decompose(code, hangul);
  if (hangul_length > 0) {
    for (int i = 0; i < hangul_length; i++) xt_norm_buffer_push(buffer, hangul[i]);
    return;
  }
  const xt_norm_decomposition *entry = xt_norm_decomposition_for(code);
  /* A recursion guard keeps a malformed table from overflowing the stack;
   * the generated data is acyclic and never gets close. */
  if (!entry || (entry->compatibility && !compatibility) || depth > 32) {
    xt_norm_buffer_push(buffer, code);
    return;
  }
  for (uint32_t i = 0; i < entry->length; i++) {
    xt_norm_decompose_code(XT_NORM_DECOMPOSITION_DATA[entry->offset + i], compatibility, buffer, depth + 1);
  }
}

/* Canonical ordering: a stable sort of every run of non-starters by combining
 * class. Runs are short, so insertion sort is the right tool. */
static void xt_norm_reorder(uint32_t *items, size_t length) {
  for (size_t i = 1; i < length; i++) {
    uint8_t current = xt_norm_class_of(items[i]);
    if (current == 0) continue;
    size_t j = i;
    while (j > 0) {
      uint8_t previous = xt_norm_class_of(items[j - 1]);
      if (previous <= current) break;
      uint32_t swap = items[j - 1];
      items[j - 1] = items[j];
      items[j] = swap;
      j--;
    }
  }
}

/* Canonical composition in place; returns the new length. */
static size_t xt_norm_compose(uint32_t *items, size_t length) {
  size_t write = 0;
  size_t starter_index = 0;
  uint32_t starter = 0;
  int has_starter = 0;
  uint8_t last_class = 0;
  for (size_t i = 0; i < length; i++) {
    uint32_t code = items[i];
    uint8_t combining = xt_norm_class_of(code);
    if (has_starter && (last_class < combining || last_class == 0)) {
      uint32_t composite = xt_norm_compose_pair(starter, code);
      if (composite != 0) {
        items[starter_index] = composite;
        starter = composite;
        continue;
      }
    }
    if (combining == 0) {
      starter = code;
      starter_index = write;
      has_starter = 1;
      last_class = 0;
    } else {
      last_class = combining;
    }
    items[write++] = code;
  }
  return write;
}

static int xt_norm_form_of(xt_value formValue) {
  if (formValue == XT_UNDEFINED) return XT_NORMALIZE_NFC;
  xt_string *form = xt_as_string(xt_to_string(formValue));
  const char *name = form ? xt_string_bytes(form) : "";
  if (strcmp(name, "NFC") == 0) return XT_NORMALIZE_NFC;
  if (strcmp(name, "NFD") == 0) return XT_NORMALIZE_NFD;
  if (strcmp(name, "NFKC") == 0) return XT_NORMALIZE_NFKC;
  if (strcmp(name, "NFKD") == 0) return XT_NORMALIZE_NFKD;
  xt_value argument = xt_string_from_cstr(
      "The normalization form should be one of NFC, NFD, NFKC, NFKD.");
  xt_throw(xt_range_error_ctor(1, &argument));
  return XT_NORMALIZE_NFC;
}

xt_value xt_string_normalize(xt_value value, xt_value formValue) {
  int form = xt_norm_form_of(formValue);
  xt_string *s = xt_as_string(value);
  if (!s) return value;
  if (s->length == 0) return value;
  /* Pure ASCII is invariant under every normalization form. */
  if (xt_string_utf16_length(s) == s->length) return value;

  int compatibility = form == XT_NORMALIZE_NFKC || form == XT_NORMALIZE_NFKD;
  int compose = form == XT_NORMALIZE_NFC || form == XT_NORMALIZE_NFKC;

  const char *bytes = xt_string_bytes(s);
  xt_norm_buffer buffer = {NULL, 0, (size_t)s->utf16_length + 8};
  buffer.items = (uint32_t *)malloc(buffer.capacity * sizeof(uint32_t));
  if (!buffer.items) abort();

  size_t offset = 0;
  while (offset < s->length) {
    size_t width = 0;
    uint32_t code = xt_utf8_decode(bytes + offset, s->length - offset, &width);
    if (width == 0) break;
    xt_norm_decompose_code(code, compatibility, &buffer, 0);
    offset += width;
  }
  xt_norm_reorder(buffer.items, buffer.length);
  size_t length = compose ? xt_norm_compose(buffer.items, buffer.length) : buffer.length;

  xt_string *out = xt_string_alloc(length * 4 + 1);
  char *encoded = xt_string_mutable(out);
  size_t written = 0;
  for (size_t i = 0; i < length; i++) written += xt_utf8_encode(buffer.items[i], encoded + written);
  free(buffer.items);
  out->length = (uint32_t)written;
  xt_string_finish(out);
  return XT_FROM_PTR(XT_TAG_STRING, out);
}
