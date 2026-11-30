/* ------------------------------------------------------------------------- */
/* Output and inspection                                                     */
/* ------------------------------------------------------------------------- */

/* Defined in `xt_io/console.inc`, which is included after this file. */
void xt_write_console_utf8(FILE *stream, const char *bytes, size_t length);

/* Write UTF-8 bytes, turning a lone surrogate half (WTF-8) into U+FFFD. Node's
 * terminal encoding does the same, so `console.log("😀"[0])` prints one
 * replacement character instead of emitting invalid UTF-8. Bytes are buffered
 * so a multi-byte character reaches the console as one WriteConsoleW call. */
static void xt_print_utf8(FILE *out, const char *bytes, size_t length) {
  char buffer[1024];
  size_t used = 0;
  size_t offset = 0;
  while (offset < length) {
    unsigned char c = (unsigned char)bytes[offset];
    if (c == 0xED && offset + 2 < length) {
      unsigned char second = (unsigned char)bytes[offset + 1];
      unsigned char third = (unsigned char)bytes[offset + 2];
      if (second >= 0xA0 && second <= 0xBF && third >= 0x80 && third <= 0xBF) {
        if (used + 3 > sizeof(buffer)) {
          xt_write_console_utf8(out, buffer, used);
          used = 0;
        }
        memcpy(buffer + used, "\xEF\xBF\xBD", 3);
        used += 3;
        offset += 3;
        continue;
      }
    }
    if (used == sizeof(buffer)) {
      xt_write_console_utf8(out, buffer, used);
      used = 0;
    }
    buffer[used++] = (char)c;
    offset++;
  }
  if (used > 0) xt_write_console_utf8(out, buffer, used);
}

static void xt_print_value(xt_value v, FILE *out) {
  if (XT_IS_STRING(v)) {
    xt_string *s = xt_as_string(v);
    xt_print_utf8(out, xt_string_bytes(s), s->length);
    return;
  }
  xt_value text = xt_to_string(v);
  xt_string *s = xt_as_string(text);
  xt_print_utf8(out, xt_string_bytes(s), s->length);
}

void xt_print(xt_value v) { xt_print_value(v, stdout); }
void xt_println(xt_value v) {
  xt_print_value(v, stdout);
  fputc('\n', stdout);
}

/*
 * console.log applies a Node-like inspection format: strings unquoted at the
 * top level, arrays as `[ a, b ]` and objects as `{ key: value }`.
 *
 * Recursion tracks the ancestor chain so self-referential containers print
 * Node's `[Circular *N]` marker instead of recursing forever. `N` is the
 * 1-based position of the repeated container in the current path.
 */
#define XT_INSPECT_MAX_DEPTH 512
static const void *xt_inspect_stack[XT_INSPECT_MAX_DEPTH];
static int xt_inspect_depth = 0;

static int xt_inspect_seen(const void *ptr) {
  for (int i = 0; i < xt_inspect_depth; i++) {
    if (xt_inspect_stack[i] == ptr) return i + 1;
  }
  return 0;
}

static void xt_inspect_push(const void *ptr) {
  if (xt_inspect_depth < XT_INSPECT_MAX_DEPTH) xt_inspect_stack[xt_inspect_depth++] = ptr;
}

static void xt_inspect_pop(void) {
  if (xt_inspect_depth > 0) xt_inspect_depth--;
}

static int xt_inspect_identifier_key(xt_string *key) {
  if (key->length == 0) return 0;
  const char *bytes = xt_string_bytes(key);
  char c = bytes[0];
  if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' || c == '$')) return 0;
  for (uint32_t i = 1; i < key->length; i++) {
    c = bytes[i];
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$')) return 0;
  }
  return 1;
}

/* Render a string the way `util.inspect` does inside a container: quoted,
 * preferring whichever quote character needs fewer escapes. */
static void xt_inspect_string(xt_string *s, FILE *out) {
  const char *bytes = xt_string_bytes(s);
  int hasSingle = 0;
  int hasDouble = 0;
  char plain[512];
  size_t plainUsed = 0;
  for (uint32_t i = 0; i < s->length; i++) {
    if (bytes[i] == '\'') hasSingle = 1;
    else if (bytes[i] == '"') hasDouble = 1;
  }
  char quote = (hasSingle && !hasDouble) ? '"' : '\'';
  fputc(quote, out);
  for (uint32_t i = 0; i < s->length; i++) {
    unsigned char c = (unsigned char)bytes[i];
    if (c >= 0x20 && c < 0x7F && c != (unsigned char)quote && c != '\\') {
      if (plainUsed == sizeof(plain)) {
        xt_write_console_utf8(out, plain, plainUsed);
        plainUsed = 0;
      }
      plain[plainUsed++] = (char)c;
      continue;
    }
    if (plainUsed > 0) {
      xt_write_console_utf8(out, plain, plainUsed);
      plainUsed = 0;
    }
    switch (c) {
      case '\\': fputs("\\\\", out); break;
      case '\n': fputs("\\n", out); break;
      case '\r': fputs("\\r", out); break;
      case '\t': fputs("\\t", out); break;
      case '\f': fputs("\\f", out); break;
      case '\b': fputs("\\b", out); break;
      case '\v': fputs("\\v", out); break;
      default:
        if (c == (unsigned char)quote) { fputc('\\', out); fputc(c, out); }
        else if (c < 0x20) fprintf(out, "\\x%02x", c);
        else if (c == 0xED && i + 2 < s->length) {
          unsigned char second = (unsigned char)bytes[i + 1];
          unsigned char third = (unsigned char)bytes[i + 2];
          if (second >= 0xA0 && second <= 0xBF && third >= 0x80 && third <= 0xBF) {
            unsigned code = ((unsigned)(c & 0x0F) << 12) | ((unsigned)(second & 0x3F) << 6) |
                            (unsigned)(third & 0x3F);
            fprintf(out, "\\u%04x", code);
            i += 2;
          } else {
            xt_write_console_utf8(out, (const char *)&c, 1);
          }
        }
        else {
          /* A UTF-8 lead byte: emit it with the following continuation bytes. */
          char run[4];
          size_t runLength = 1;
          while (runLength < 4 && i + runLength < s->length &&
                 (((unsigned char)bytes[i + runLength]) & 0xC0) == 0x80) {
            run[runLength] = bytes[i + runLength];
            runLength++;
          }
          run[0] = (char)c;
          xt_write_console_utf8(out, run, runLength);
          i += (uint32_t)runLength - 1;
        }
    }
  }
  if (plainUsed > 0) xt_write_console_utf8(out, plain, plainUsed);
  fputc(quote, out);
}

static void xt_inspect(xt_value v, FILE *out, int nested) {
  if (xt_is_symbol(v)) {
    xt_string *text = xt_as_string(xt_symbol_to_string(v));
    xt_print_utf8(out, xt_string_bytes(text), text->length);
    return;
  }
  if (XT_IS_BIGINT(v)) {
    xt_value text = xt_bigint_to_decimal(v);
    xt_string *s = xt_as_string(text);
    xt_print_utf8(out, xt_string_bytes(s), s->length);
    fputc('n', out);
    return;
  }
  if (nested && XT_IS_STRING(v)) {
    xt_inspect_string(xt_as_string(v), out);
    return;
  }
  if (XT_IS_ARRAY(v)) {
    xt_array *array = (xt_array *)XT_GET_PTR(v);
    int seen = xt_inspect_seen(array);
    if (seen > 0) {
      fprintf(out, "[Circular *%d]", seen);
      return;
    }
    if (xt_inspect_depth >= XT_INSPECT_MAX_DEPTH) {
      fputs("[Array]", out);
      return;
    }
    xt_inspect_push(array);
    fputc('[', out);
    for (uint32_t i = 0; i < array->length; i++) {
      if (i > 0) fputs(", ", out);
      else fputc(' ', out);
      xt_inspect(array->items[i], out, 1);
    }
    if (XT_IS_OBJECT(array->extra)) {
      xt_object *extra = (xt_object *)XT_GET_PTR(array->extra);
      for (uint32_t i = 0; i < extra->count; i++) {
        if (array->length > 0 || i > 0) fputs(", ", out);
        else fputc(' ', out);
        xt_value key = extra->properties[i].key;
        if (xt_is_symbol(key)) {
          xt_string *text = xt_as_string(xt_symbol_to_string(key));
          xt_print_utf8(out, xt_string_bytes(text), text->length);
        } else {
          xt_string *keyString = xt_as_string(key);
          xt_print_utf8(out, xt_string_bytes(keyString), keyString->length);
        }
        fputs(": ", out);
        xt_inspect(extra->properties[i].value, out, 1);
      }
    }
    if (array->length > 0 || (XT_IS_OBJECT(array->extra) && ((xt_object *)XT_GET_PTR(array->extra))->count > 0)) fputc(' ', out);
    fputc(']', out);
    xt_inspect_pop();
    return;
  }
  int typedKind = xt_typed_array_kind_of(v);
  if (typedKind >= 0) {
    const char *name = xt_typed_array_name_of(typedKind);
    uint32_t length = (uint32_t)xt_to_number(xt_get(v, xt_string_from_cstr("length")));
    fprintf(out, "%s(%u) [", name ? name : "TypedArray", length);
    for (uint32_t i = 0; i < length; i++) {
      fputs(i == 0 ? " " : ", ", out);
      xt_inspect(xt_typed_array_read(v, i), out, 1);
    }
    if (length > 0) fputc(' ', out);
    fputc(']', out);
    return;
  }
  if (XT_IS_OBJECT(v)) {
    xt_object *obj = (xt_object *)XT_GET_PTR(v);
    /* Map, Set, Date, RegExp, Promise, generators and iterators are heap
     * objects with their own struct layouts, so treating them as `xt_object`
     * and reading `count`/`properties` reads unrelated memory (it used to
     * crash on a non-empty Map). Format each kind from its real fields. */
    switch (obj->header.kind) {
      case XT_OBJECT_KIND_MAP: {
        xt_map *map = (xt_map *)obj;
        int seenMap = xt_inspect_seen(map);
        if (seenMap > 0) {
          fprintf(out, "[Circular *%d]", seenMap);
          return;
        }
        if (xt_inspect_depth >= XT_INSPECT_MAX_DEPTH) {
          fputs("[Map]", out);
          return;
        }
        xt_inspect_push(map);
        fprintf(out, "Map(%u) {", map->count);
        for (uint32_t i = 0; i < map->count; i++) {
          fputs(i == 0 ? " " : ", ", out);
          xt_inspect(map->keys[i], out, 1);
          fputs(" => ", out);
          xt_inspect(map->values[i], out, 1);
        }
        if (map->count > 0) fputc(' ', out);
        fputc('}', out);
        xt_inspect_pop();
        return;
      }
      case XT_OBJECT_KIND_SET: {
        xt_set_object *set = (xt_set_object *)obj;
        int seenSet = xt_inspect_seen(set);
        if (seenSet > 0) {
          fprintf(out, "[Circular *%d]", seenSet);
          return;
        }
        if (xt_inspect_depth >= XT_INSPECT_MAX_DEPTH) {
          fputs("[Set]", out);
          return;
        }
        xt_inspect_push(set);
        fprintf(out, "Set(%u) {", set->count);
        for (uint32_t i = 0; i < set->count; i++) {
          fputs(i == 0 ? " " : ", ", out);
          xt_inspect(set->values[i], out, 1);
        }
        if (set->count > 0) fputc(' ', out);
        fputc('}', out);
        xt_inspect_pop();
        return;
      }
      case XT_OBJECT_KIND_DATE: {
        /* `Date.prototype.toISOString` is the representation Node prints. */
        xt_value text = xt_call_method(v, xt_string_from_cstr("toISOString"), 0, NULL);
        xt_inspect(text, out, 0);
        return;
      }
      case XT_OBJECT_KIND_REGEXP: {
        xt_regexp *regexp = (xt_regexp *)obj;
        fputc('/', out);
        xt_inspect(regexp->source, out, 0);
        fputc('/', out);
        xt_inspect(regexp->flags, out, 0);
        return;
      }
      case XT_OBJECT_KIND_PROMISE: {
        int state = xt_promise_state_of(v);
        fputs("Promise { ", out);
        if (state == XT_PROMISE_PENDING) {
          fputs("<pending>", out);
        } else {
          if (state == XT_PROMISE_REJECTED) fputs("<rejected> ", out);
          xt_inspect(xt_promise_value_of(v), out, 1);
        }
        fputs(" }", out);
        return;
      }
      case XT_OBJECT_KIND_WEAK_MAP:
        fputs("WeakMap { <items unknown> }", out);
        return;
      case XT_OBJECT_KIND_WEAK_SET:
        fputs("WeakSet { <items unknown> }", out);
        return;
      case XT_OBJECT_KIND_WEAK_REF:
        fputs("WeakRef {}", out);
        return;
      case XT_OBJECT_KIND_GENERATOR:
        fputs("Object [Generator] {}", out);
        return;
      case XT_OBJECT_KIND_ITERATOR:
      case XT_OBJECT_KIND_ASYNC:
        /* Internal helper objects have no useful user-visible shape. */
        fputs("[object Object]", out);
        return;
      default:
        /* XT_OBJECT_KIND_OBJECT and XT_OBJECT_KIND_ERROR share the property
         * bag layout and fall through to the generic formatter below. */
        break;
    }
    int seen = xt_inspect_seen(obj);
    if (seen > 0) {
      fprintf(out, "[Circular *%d]", seen);
      return;
    }
    if (xt_inspect_depth >= XT_INSPECT_MAX_DEPTH) {
      fputs("[Object]", out);
      return;
    }
    xt_inspect_push(obj);
    fputc('{', out);
    /* `util.inspect` lists string keys first, then symbol keys, in insertion
     * order; symbol keys are printed without brackets. */
    int written = 0;
    for (int pass = 0; pass < 2; pass++) {
      for (uint32_t i = 0; i < obj->count; i++) {
        xt_value key = obj->properties[i].key;
        int isSymbol = xt_is_symbol(key);
        if ((pass == 0) == isSymbol) continue;
        if (written > 0) fputs(", ", out);
        else fputc(' ', out);
        written++;
        if (isSymbol) {
          xt_string *text = xt_as_string(xt_symbol_to_string(key));
          xt_print_utf8(out, xt_string_bytes(text), text->length);
        } else {
          xt_string *keyString = xt_as_string(key);
          if (xt_inspect_identifier_key(keyString)) xt_print_utf8(out, xt_string_bytes(keyString), keyString->length);
          else xt_inspect_string(keyString, out);
        }
        fputs(": ", out);
        xt_inspect(obj->properties[i].value, out, 1);
      }
    }
    if (written > 0) fputc(' ', out);
    fputc('}', out);
    xt_inspect_pop();
    return;
  }
  xt_print_value(v, out);
}

/* Inspect one top-level value; reset the ancestor chain so nested console
 * calls (or a `longjmp` out of a throw) never leave stale state behind. */
static void xt_inspect_top(xt_value v, FILE *out) {
  xt_inspect_depth = 0;
  xt_inspect(v, out, 0);
}

void xt_console_log(int32_t argc, xt_value *argv) {
  for (int32_t i = 0; i < argc; i++) {
    if (i > 0) fputc(' ', stdout);
    xt_inspect_top(argv[i], stdout);
  }
  fputc('\n', stdout);
}

static void xt_console_write(int32_t argc, xt_value *argv, FILE *out) {
  for (int32_t i = 0; i < argc; i++) {
    if (i > 0) fputc(' ', out);
    xt_inspect_top(argv[i], out);
  }
  fputc('\n', out);
}
