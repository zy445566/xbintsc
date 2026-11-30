/* -- small helpers -------------------------------------------------------- */

static void xt_re_set_bit(unsigned char *bits, unsigned char c) {
  bits[c >> 3] |= (unsigned char)(1u << (c & 7));
}

static int xt_re_bit_test(const unsigned char *bits, unsigned char c) {
  return (bits[c >> 3] >> (c & 7)) & 1;
}

static unsigned char xt_re_lower(unsigned char c) {
  if (c >= 'A' && c <= 'Z') return (unsigned char)(c - 'A' + 'a');
  return c;
}

static void xt_re_add_range(unsigned char *bits, unsigned char lo, unsigned char hi) {
  unsigned int c;
  if (hi < lo) {
    unsigned char t = lo;
    lo = hi;
    hi = t;
  }
  for (c = lo; c <= hi; c++) xt_re_set_bit(bits, (unsigned char)c);
}

/* Adds a predefined class such as \d or \w. Returns 1 when handled. */
static int xt_re_add_predefined(unsigned char *bits, char e) {
  int c;
  switch (e) {
    case 'd':
      xt_re_add_range(bits, '0', '9');
      return 1;
    case 'D':
      for (c = 0; c < 256; c++)
        if (!(c >= '0' && c <= '9')) xt_re_set_bit(bits, (unsigned char)c);
      return 1;
    case 'w':
      xt_re_add_range(bits, 'a', 'z');
      xt_re_add_range(bits, 'A', 'Z');
      xt_re_add_range(bits, '0', '9');
      xt_re_set_bit(bits, '_');
      return 1;
    case 'W':
      for (c = 0; c < 256; c++) {
        int is_word = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                      (c >= '0' && c <= '9') || c == '_';
        if (!is_word) xt_re_set_bit(bits, (unsigned char)c);
      }
      return 1;
    case 's':
      xt_re_set_bit(bits, ' ');
      xt_re_set_bit(bits, '\t');
      xt_re_set_bit(bits, '\n');
      xt_re_set_bit(bits, '\r');
      xt_re_set_bit(bits, '\f');
      xt_re_set_bit(bits, '\v');
      return 1;
    case 'S':
      for (c = 0; c < 256; c++) {
        int is_space = c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
                       c == '\f' || c == '\v';
        if (!is_space) xt_re_set_bit(bits, (unsigned char)c);
      }
      return 1;
    default:
      return 0;
  }
}

/* -- code-point escapes and UTF-8 ----------------------------------------- */

static int xt_re_hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/** Parse `count` hex digits at `*index`; advance and store the value on
 *  success, leave `*index` untouched on failure. */
static int xt_re_parse_hex(const char *s, size_t *index, int count, unsigned int *value) {
  unsigned int v = 0;
  size_t i = *index;
  int k;
  for (k = 0; k < count; k++) {
    int digit = xt_re_hex_value(s[i]);
    if (digit < 0) return 0;
    v = (v << 4) | (unsigned int)digit;
    i++;
  }
  *index = i;
  *value = v;
  return 1;
}

/** Encode one code point as UTF-8 (WTF-8 for lone surrogates); returns the
 *  byte count, 1..4. */
static int xt_re_encode_utf8(unsigned int cp, unsigned char out[4]) {
  if (cp < 0x80) {
    out[0] = (unsigned char)cp;
    return 1;
  }
  if (cp < 0x800) {
    out[0] = (unsigned char)(0xC0 | (cp >> 6));
    out[1] = (unsigned char)(0x80 | (cp & 0x3F));
    return 2;
  }
  if (cp < 0x10000) {
    out[0] = (unsigned char)(0xE0 | (cp >> 12));
    out[1] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
    out[2] = (unsigned char)(0x80 | (cp & 0x3F));
    return 3;
  }
  out[0] = (unsigned char)(0xF0 | (cp >> 18));
  out[1] = (unsigned char)(0x80 | ((cp >> 12) & 0x3F));
  out[2] = (unsigned char)(0x80 | ((cp >> 6) & 0x3F));
  out[3] = (unsigned char)(0x80 | (cp & 0x3F));
  return 4;
}

/** Decode one UTF-8 code point at byte offset `pos`; returns the byte count.
 *  An invalid byte decodes as one byte with `*cp = 0xFFFFFFFF`, so a negated
 *  class can still consume it (and a positive class never matches it). */
static int xt_re_decode_utf8(const char *s, size_t len, size_t pos, unsigned int *cp) {
  unsigned char b0 = (unsigned char)s[pos];
  unsigned int v;
  unsigned int min;
  int need;
  int k;
  if (b0 < 0x80) {
    *cp = b0;
    return 1;
  }
  if ((b0 & 0xE0) == 0xC0) {
    need = 1;
    v = b0 & 0x1Fu;
    min = 0x80;
  } else if ((b0 & 0xF0) == 0xE0) {
    need = 2;
    v = b0 & 0x0Fu;
    min = 0x800;
  } else if ((b0 & 0xF8) == 0xF0) {
    need = 3;
    v = b0 & 0x07u;
    min = 0x10000;
  } else {
    *cp = 0xFFFFFFFFu;
    return 1;
  }
  if (pos + (size_t)need >= len) {
    *cp = 0xFFFFFFFFu;
    return 1;
  }
  for (k = 1; k <= need; k++) {
    unsigned char b = (unsigned char)s[pos + (size_t)k];
    if ((b & 0xC0) != 0x80) {
      *cp = 0xFFFFFFFFu;
      return 1;
    }
    v = (v << 6) | (unsigned int)(b & 0x3F);
  }
  if (v < min || v > 0x10FFFFu) {
    *cp = 0xFFFFFFFFu;
    return 1;
  }
  *cp = v;
  return need + 1;
}

/* -- non-ASCII class members ---------------------------------------------- */

static xt_re_charset *xt_re_charset_new(void) {
  return (xt_re_charset *)calloc(1, sizeof(xt_re_charset));
}

static int xt_re_charset_add_cp(xt_re_charset *set, unsigned int cp) {
  unsigned int *grown =
      (unsigned int *)realloc(set->cps, sizeof(unsigned int) * (size_t)(set->cpCount + 1));
  if (!grown) return 0;
  set->cps = grown;
  set->cps[set->cpCount++] = cp;
  return 1;
}

static int xt_re_charset_add_range(xt_re_charset *set, unsigned int lo, unsigned int hi) {
  xt_re_cp_range *grown;
  if (hi < lo) {
    unsigned int swap = lo;
    lo = hi;
    hi = swap;
  }
  grown = (xt_re_cp_range *)realloc(set->ranges,
                                    sizeof(xt_re_cp_range) * (size_t)(set->rangeCount + 1));
  if (!grown) return 0;
  set->ranges = grown;
  set->ranges[set->rangeCount].lo = lo;
  set->ranges[set->rangeCount].hi = hi;
  set->rangeCount++;
  return 1;
}

static void xt_re_charset_free(xt_re_charset *set) {
  if (!set) return;
  free(set->cps);
  free(set->ranges);
  free(set);
}
