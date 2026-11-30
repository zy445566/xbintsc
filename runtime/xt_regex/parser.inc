/* -- parser --------------------------------------------------------------- */

typedef struct {
  const char *s;
  size_t i;
  int error;
  int groupCount;
} xt_re_parser;

static void xt_re_free_alt(xt_re_alt *alt);

static xt_re_node *xt_re_new_node(int type) {
  xt_re_node *n = (xt_re_node *)calloc(1, sizeof(xt_re_node));
  if (n) n->type = type;
  return n;
}

static xt_re_node *xt_re_new_char(unsigned char c) {
  xt_re_node *n = xt_re_new_node(XT_RE_CHAR);
  if (n) n->ch = c;
  return n;
}

static xt_re_node *xt_re_new_class(const unsigned char *bits) {
  xt_re_node *n = xt_re_new_node(XT_RE_CLASS);
  if (!n) return NULL;
  n->classbits = (unsigned char *)malloc(32);
  if (!n->classbits) {
    free(n);
    return NULL;
  }
  memcpy(n->classbits, bits, 32);
  return n;
}

/** A single code point atom (`\uXXXX`, `\xHH`) that matches the code point's
 *  UTF-8 bytes as one unit, so the byte-oriented matcher advances 1-4 bytes. */
static xt_re_node *xt_re_new_seq(unsigned int cp) {
  xt_re_node *n = xt_re_new_node(XT_RE_SEQ);
  if (!n) return NULL;
  n->seqLen = xt_re_encode_utf8(cp, n->seq);
  return n;
}

static void xt_re_push_piece(xt_re_concat *c, xt_re_node *node, int quant, int lazy, int min,
                             int max) {
  if (c->count == c->capacity) {
    int next = c->capacity ? c->capacity * 2 : 4;
    xt_re_piece *grown = (xt_re_piece *)realloc(c->pieces, (size_t)next * sizeof(xt_re_piece));
    if (!grown) return;
    c->pieces = grown;
    c->capacity = next;
  }
  c->pieces[c->count].node = node;
  c->pieces[c->count].quant = quant;
  c->pieces[c->count].lazy = lazy;
  c->pieces[c->count].min = min;
  c->pieces[c->count].max = max;
  c->count++;
}

static void xt_re_push_branch(xt_re_alt *alt, xt_re_concat c) {
  if (alt->count == alt->capacity) {
    int next = alt->capacity ? alt->capacity * 2 : 4;
    xt_re_concat *grown = (xt_re_concat *)realloc(alt->branches, (size_t)next * sizeof(xt_re_concat));
    if (!grown) return;
    alt->branches = grown;
    alt->capacity = next;
  }
  alt->branches[alt->count++] = c;
}

static xt_re_alt *xt_re_parse_alt(xt_re_parser *p);

static xt_re_node *xt_re_parse_escape(xt_re_parser *p) {
  char c;
  p->i++; /* consume backslash */
  c = p->s[p->i];
  if (!c) {
    p->error = 1;
    return NULL;
  }
  p->i++;
  if (c == 'd' || c == 'D' || c == 'w' || c == 'W' || c == 's' || c == 'S') {
    unsigned char bits[32];
    xt_re_node *n;
    memset(bits, 0, sizeof(bits));
    xt_re_add_predefined(bits, c);
    n = xt_re_new_class(bits);
    if (!n) p->error = 1;
    return n;
  }
  if (c == 'n') return xt_re_new_char('\n');
  if (c == 't') return xt_re_new_char('\t');
  if (c == 'r') return xt_re_new_char('\r');
  if (c == 'f') return xt_re_new_char('\f');
  if (c == 'v') return xt_re_new_char('\v');
  if (c == '0') return xt_re_new_char('\0');
  if (c == 'u' || c == 'x') {
    size_t index = p->i;
    unsigned int cp = 0;
    if (xt_re_parse_hex(p->s, &index, c == 'u' ? 4 : 2, &cp)) {
      p->i = index;
      return xt_re_new_seq(cp);
    }
    /* Not enough hex digits: JavaScript treats `\u`/`\x` as a literal
     * `u`/`x`, leaving the following characters to be parsed normally. */
    return xt_re_new_char((unsigned char)c);
  }
  return xt_re_new_char((unsigned char)c);
}

/** Parse one class member: `\n`/`\t`/`\r`/`\f`/`\v`/`\0`, `\uXXXX`, `\xHH`,
 *  or a literal UTF-8 code point. The caller handles the predefined classes
 *  (`\d`, `\w`, `\s`, …) because they expand to more than one member. */
static void xt_re_parse_class_member(xt_re_parser *p, unsigned int *cp) {
  if (p->s[p->i] == '\\' && p->s[p->i + 1]) {
    char e;
    p->i++;
    e = p->s[p->i++];
    if (e == 'n') {
      *cp = '\n';
      return;
    }
    if (e == 't') {
      *cp = '\t';
      return;
    }
    if (e == 'r') {
      *cp = '\r';
      return;
    }
    if (e == 'f') {
      *cp = '\f';
      return;
    }
    if (e == 'v') {
      *cp = '\v';
      return;
    }
    if (e == '0') {
      *cp = 0;
      return;
    }
    if (e == 'u' || e == 'x') {
      size_t index = p->i;
      unsigned int value = 0;
      if (xt_re_parse_hex(p->s, &index, e == 'u' ? 4 : 2, &value)) {
        p->i = index;
        *cp = value;
        return;
      }
      *cp = (unsigned char)e;
      return;
    }
    *cp = (unsigned char)e;
    return;
  }
  {
    size_t start = p->i;
    int width = xt_re_decode_utf8(p->s, strlen(p->s), p->i, cp);
    if (*cp == 0xFFFFFFFFu) *cp = (unsigned char)p->s[start];
    p->i += (size_t)width;
  }
}

static xt_re_node *xt_re_parse_class(xt_re_parser *p) {
  unsigned char bits[32];
  int negate = 0;
  int first = 1;
  xt_re_charset *set = NULL;
  xt_re_node *n;

  memset(bits, 0, sizeof(bits));
  p->i++; /* consume '[' */
  if (p->s[p->i] == '^') {
    negate = 1;
    p->i++;
  }
  while (p->s[p->i] && (p->s[p->i] != ']' || first)) {
    unsigned int lo = 0;
    unsigned int hi = 0;
    int have_hi = 0;
    first = 0;
    if (p->s[p->i] == '\\' && p->s[p->i + 1]) {
      char e = p->s[p->i + 1];
      if (e == 'd' || e == 'D' || e == 'w' || e == 'W' || e == 's' || e == 'S') {
        p->i += 2;
        xt_re_add_predefined(bits, e);
        continue;
      }
    }
    xt_re_parse_class_member(p, &lo);
    if (p->s[p->i] == '-' && p->s[p->i + 1] && p->s[p->i + 1] != ']') {
      p->i++; /* consume '-' */
      xt_re_parse_class_member(p, &hi);
      have_hi = 1;
    }
    if (have_hi) {
      if (lo < 0x80 && hi < 0x80) {
        xt_re_add_range(bits, (unsigned char)lo, (unsigned char)hi);
      } else {
        if (!set) set = xt_re_charset_new();
        if (!set || !xt_re_charset_add_range(set, lo, hi)) {
          xt_re_charset_free(set);
          p->error = 1;
          return NULL;
        }
      }
    } else if (lo < 0x80) {
      xt_re_set_bit(bits, (unsigned char)lo);
    } else {
      if (!set) set = xt_re_charset_new();
      if (!set || !xt_re_charset_add_cp(set, lo)) {
        xt_re_charset_free(set);
        p->error = 1;
        return NULL;
      }
    }
  }
  if (p->s[p->i] != ']') {
    xt_re_charset_free(set);
    p->error = 1;
    return NULL;
  }
  p->i++;
  if (!set) {
    if (negate) {
      int c;
      for (c = 0; c < 32; c++) bits[c] = (unsigned char)~bits[c];
    }
    n = xt_re_new_class(bits);
    if (!n) p->error = 1;
    return n;
  }
  set->negate = negate;
  memcpy(set->bits, bits, 32);
  n = xt_re_new_node(XT_RE_CHARSET);
  if (!n) {
    xt_re_charset_free(set);
    p->error = 1;
    return NULL;
  }
  n->charset = set;
  return n;
}

static xt_re_node *xt_re_parse_atom(xt_re_parser *p) {
  char c = p->s[p->i];
  if (c == '(') {
    xt_re_node *n;
    xt_re_alt *group;
    int index;
    p->i++;
    /* Number the group as soon as its '(' is seen so nested groups keep
     * POSIX/JavaScript numbering (opening-paren order). */
    index = ++p->groupCount;
    group = xt_re_parse_alt(p);
    if (p->error) return NULL;
    if (p->s[p->i] != ')') {
      p->error = 1;
      xt_re_free_alt(group);
      return NULL;
    }
    p->i++;
    n = xt_re_new_node(XT_RE_GROUP);
    if (!n) {
      p->error = 1;
      return NULL;
    }
    n->group = group;
    n->groupIndex = index;
    return n;
  }
  if (c == '[') return xt_re_parse_class(p);
  if (c == '.') {
    p->i++;
    return xt_re_new_node(XT_RE_ANY);
  }
  if (c == '^') {
    p->i++;
    return xt_re_new_node(XT_RE_BOL);
  }
  if (c == '$') {
    p->i++;
    return xt_re_new_node(XT_RE_EOL);
  }
  if (c == '\\') return xt_re_parse_escape(p);
  if (c == '\0') {
    p->error = 1;
    return NULL;
  }
  p->i++;
  return xt_re_new_char((unsigned char)c);
}

/** Parse `{n}`, `{n,}` or `{n,m}` starting at `p->i`. On success advances past
 * the closing brace and reports the bounds. A malformed group (or one whose
 * bound is unreasonable) is left untouched so its `{` is matched as a literal,
 * which is what JavaScript does for `a{` and `a{x}`; an inverted range such as
 * `a{2,1}` is treated as literal too rather than rejected. */
static int xt_re_parse_brace(xt_re_parser *p, int *min, int *max) {
  size_t i = p->i;
  long low = 0;
  long high = 0;
  int have_low = 0;
  int have_high = 0;
  if (p->s[i] != '{') return 0;
  i++;
  while (p->s[i] >= '0' && p->s[i] <= '9') {
    low = low * 10 + (p->s[i] - '0');
    if (low > XT_RE_MAX_REPEAT) return 0;
    have_low = 1;
    i++;
  }
  if (!have_low) return 0;
  if (p->s[i] == '}') {
    i++;
    *min = (int)low;
    *max = (int)low;
    p->i = i;
    return 1;
  }
  if (p->s[i] != ',') return 0;
  i++;
  while (p->s[i] >= '0' && p->s[i] <= '9') {
    high = high * 10 + (p->s[i] - '0');
    if (high > XT_RE_MAX_REPEAT) return 0;
    have_high = 1;
    i++;
  }
  if (p->s[i] != '}') return 0;
  i++;
  if (have_high && high < low) return 0;
  *min = (int)low;
  *max = have_high ? (int)high : -1;
  p->i = i;
  return 1;
}

static void xt_re_parse_concat(xt_re_parser *p, xt_re_concat *out) {
  while (p->s[p->i] && p->s[p->i] != '|' && p->s[p->i] != ')') {
    xt_re_node *node = xt_re_parse_atom(p);
    int quant = XT_RE_Q_NONE;
    int lazy = 0;
    int min = 0;
    int max = 0;
    if (p->error || !node) {
      p->error = 1;
      return;
    }
    if (p->s[p->i] == '*') {
      quant = XT_RE_Q_STAR;
      min = 0;
      max = -1;
      p->i++;
    } else if (p->s[p->i] == '+') {
      quant = XT_RE_Q_PLUS;
      min = 1;
      max = -1;
      p->i++;
    } else if (p->s[p->i] == '?') {
      quant = XT_RE_Q_QUEST;
      min = 0;
      max = 1;
      p->i++;
    } else if (p->s[p->i] == '{') {
      int range_min = 0;
      int range_max = 0;
      if (xt_re_parse_brace(p, &range_min, &range_max)) {
        quant = XT_RE_Q_RANGE;
        min = range_min;
        max = range_max;
      }
    }
    if (quant != XT_RE_Q_NONE && p->s[p->i] == '?') {
      lazy = 1;
      p->i++;
    }
    xt_re_push_piece(out, node, quant, lazy, min, max);
  }
}

static xt_re_alt *xt_re_parse_alt(xt_re_parser *p) {
  xt_re_alt *alt = (xt_re_alt *)calloc(1, sizeof(xt_re_alt));
  if (!alt) {
    p->error = 1;
    return NULL;
  }
  for (;;) {
    xt_re_concat concat;
    memset(&concat, 0, sizeof(concat));
    xt_re_parse_concat(p, &concat);
    if (p->error) {
      free(concat.pieces);
      free(alt->branches);
      free(alt);
      return NULL;
    }
    xt_re_push_branch(alt, concat);
    if (p->s[p->i] == '|') {
      p->i++;
      continue;
    }
    break;
  }
  return alt;
}
