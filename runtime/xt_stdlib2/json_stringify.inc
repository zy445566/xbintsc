
static int xt_json_stringify_value(xt_value value, xt_value key, xt_value indent, int depth,
                                  xt_value *out);

/* The indentation unit for the `space` argument: up to 10 spaces for a
 * number, or the first 10 UTF-16 code units of a string (any characters,
 * not just spaces), matching JSON.stringify. An empty string means compact. */
static xt_value xt_json_space_unit(xt_value space) {
  if (XT_IS_NUMBER(space)) {
    int count = xt_to_int32(space);
    if (count < 0) count = 0;
    if (count > 10) count = 10;
    char spaces[10];
    memset(spaces, ' ', (size_t)count);
    return xt_string_new(spaces, (size_t)count);
  }
  if (XT_IS_STRING(space)) {
    xt_string *s = xt_as_string(space);
    const char *bytes = xt_string_bytes(s);
    size_t offset = 0;
    size_t end = 0;
    uint32_t units = 0;
    while (offset < s->length && units < 10) {
      size_t width = 0;
      uint32_t code = xt_utf8_decode(bytes + offset, s->length - offset, &width);
      units += code >= 0x10000 ? 2 : 1;
      offset += width;
      if (units <= 10) end = offset;
    }
    return xt_string_new(bytes, end);
  }
  return xt_string_from_cstr("");
}

static int xt_json_indented(xt_value unit) {
  return XT_IS_STRING(unit) && xt_as_string(unit)->length > 0;
}

static void xt_json_indent(xt_value *out, xt_value unit, int depth) {
  if (!xt_json_indented(unit)) return;
  *out = xt_add(*out, xt_string_from_cstr("\n"));
  for (int i = 0; i < depth; i++) *out = xt_add(*out, unit);
}

/* Containers on the current serialization path. A repeated pointer is a cycle;
 * serializing it would recurse until the native stack overflowed (a hard crash,
 * not the TypeError the platform throws). */
static xt_value *xt_json_path = NULL;
static uint32_t xt_json_path_count = 0;
static uint32_t xt_json_path_capacity = 0;

static void xt_json_enter(xt_value value) {
  for (uint32_t i = 0; i < xt_json_path_count; i++) {
    if (xt_json_path[i] == value) {
      xt_value message = xt_string_from_cstr("Converting circular structure to JSON");
      xt_throw(xt_type_error_ctor(1, &message));
    }
  }
  if (xt_json_path_count >= xt_json_path_capacity) {
    uint32_t capacity = xt_json_path_capacity == 0 ? 16 : xt_json_path_capacity * 2;
    xt_value *path = (xt_value *)realloc(xt_json_path, sizeof(xt_value) * capacity);
    if (!path) abort();
    xt_json_path = path;
    xt_json_path_capacity = capacity;
  }
  xt_json_path[xt_json_path_count++] = value;
}

static void xt_json_leave(void) {
  if (xt_json_path_count > 0) xt_json_path_count--;
}

/* SerializeJSONProperty step: when the value is an object it may define
 * `toJSON`, which runs with the property key before anything else is inspected.
 * Every object with a JSON form relies on this (Date included — its
 * `toJSON` is what turns it into a string), so the fast path no longer has to
 * special-case individual kinds. */
static void xt_json_apply_to_json(xt_value *value, xt_value key) {
  if (!XT_IS_OBJECT(*value) && !XT_IS_FUNCTION(*value)) return;
  xt_value toJSON = xt_get(*value, xt_string_from_cstr("toJSON"));
  if (!XT_IS_FUNCTION(toJSON)) return;
  xt_value args[1] = {key};
  *value = xt_call_with_this(toJSON, *value, 1, args);
}

/* Quote and escape one string as a JSON string literal. String values and
 * object keys both go through here: the keys used to be concatenated straight
 * between the quotes, so `{"\\a": 1}` serialized to `{"\a": 1}`, and a key
 * containing `"` produced unparseable output. Escaping follows QuoteJSONString:
 * `"` and `\` and the C control escapes, `\uXXXX` for the rest of C0 and for
 * lone surrogates, everything else verbatim. */
static xt_value xt_json_quote(xt_value value) {
  xt_value text = XT_IS_STRING(value) ? value : xt_to_string(value);
  xt_string *s = xt_as_string(text);
  if (!s) return xt_string_from_cstr("\"\"");
  const char *bytes = xt_string_bytes(s);
  xt_value out = xt_string_from_cstr("\"");
  size_t offset = 0;
  while (offset < s->length) {
    size_t width = 0;
    uint32_t code = xt_utf8_decode(bytes + offset, s->length - offset, &width);
    const char *escape = NULL;
    char buffer[8];
    if (code == '"') escape = "\\\"";
    else if (code == '\\') escape = "\\\\";
    else if (code == '\b') escape = "\\b";
    else if (code == '\f') escape = "\\f";
    else if (code == '\n') escape = "\\n";
    else if (code == '\r') escape = "\\r";
    else if (code == '\t') escape = "\\t";
    else if (code < 0x20 || (code >= 0xD800 && code <= 0xDFFF)) {
      snprintf(buffer, sizeof(buffer), "\\u%04x", (unsigned)code);
      escape = buffer;
    }
    if (escape) out = xt_add(out, xt_string_from_cstr(escape));
    else out = xt_add(out, xt_string_new(bytes + offset, width));
    offset += width;
  }
  return xt_add(out, xt_string_from_cstr("\""));
}

static void xt_json_stringify_array(xt_value value, xt_value indent, int depth, xt_value *out) {
  xt_array *array = xt_as_array(value);
  if (!array || array->length == 0) { *out = xt_add(*out, xt_string_from_cstr("[]")); return; }
  xt_json_enter(value);
  *out = xt_add(*out, xt_string_from_cstr("["));
  for (uint32_t i = 0; i < array->length; i++) {
    if (i > 0) *out = xt_add(*out, xt_string_from_cstr(","));
    xt_json_indent(out, indent, depth + 1);
    /* An array index is the key `toJSON` sees, and the element that serializes
     * to nothing (`undefined`, a function, a symbol) becomes `null`. */
    char keyBuffer[16];
    snprintf(keyBuffer, sizeof(keyBuffer), "%u", i);
    xt_value item = xt_string_from_cstr("");
    int wrote = xt_json_stringify_value(array->items[i], xt_string_from_cstr(keyBuffer), indent,
                                        depth + 1, &item);
    *out = xt_add(*out, wrote ? item : xt_string_from_cstr("null"));
  }
  xt_json_indent(out, indent, depth);
  xt_json_leave();
  *out = xt_add(*out, xt_string_from_cstr("]"));
}

static void xt_json_stringify_object(xt_value value, xt_value indent, int depth, xt_value *out) {
  xt_value keys = xt_object_keys(value);
  xt_array *array = xt_as_array(keys);
  xt_value body = xt_string_from_cstr("");
  int written = 0;
  xt_json_enter(value);
  if (array) {
    for (uint32_t i = 0; i < array->length; i++) {
      xt_value key = array->items[i];
      xt_value item = xt_string_from_cstr("");
      /* `undefined`, functions and symbols are omitted from objects - including
       * a value whose `toJSON` returned one, which is why the decision is made
       * after serializing the child. */
      if (!xt_json_stringify_value(xt_get(value, key), key, indent, depth + 1, &item)) continue;
      if (written > 0) body = xt_add(body, xt_string_from_cstr(","));
      written++;
      xt_json_indent(&body, indent, depth + 1);
      body = xt_add(body, xt_json_quote(key));
      body = xt_add(body, xt_string_from_cstr(":"));
      if (xt_json_indented(indent)) body = xt_add(body, xt_string_from_cstr(" "));
      body = xt_add(body, item);
    }
  }
  xt_json_leave();
  if (written == 0) { *out = xt_add(*out, xt_string_from_cstr("{}")); return; }
  *out = xt_add(*out, xt_string_from_cstr("{"));
  *out = xt_add(*out, body);
  xt_json_indent(out, indent, depth);
  *out = xt_add(*out, xt_string_from_cstr("}"));
}

static int xt_json_stringify_value(xt_value value, xt_value key, xt_value indent, int depth,
                                  xt_value *out) {
  xt_json_apply_to_json(&value, key);
  if (value == XT_UNDEFINED || XT_IS_FUNCTION(value) || xt_is_symbol(value)) return 0;
  if (value == XT_NULL) { *out = xt_add(*out, xt_string_from_cstr("null")); return 1; }
  if (XT_IS_BIGINT(value)) {
    xt_throw(xt_error_from_message("TypeError: Do not know how to serialize a BigInt"));
    return 0;
  }
  if (XT_IS_BOOL(value)) { *out = xt_add(*out, value == XT_TRUE ? xt_string_from_cstr("true") : xt_string_from_cstr("false")); return 1; }
  if (XT_IS_NUMBER(value)) {
    double d = xt_to_double(value);
    if (!isfinite(d)) *out = xt_add(*out, xt_string_from_cstr("null"));
    else *out = xt_add(*out, xt_to_string(value));
    return 1;
  }
  if (XT_IS_STRING(value)) { *out = xt_add(*out, xt_json_quote(value)); return 1; }
  if (XT_IS_ARRAY(value)) { xt_json_stringify_array(value, indent, depth, out); return 1; }
  if (XT_IS_OBJECT(value)) {
    /* Map/Set/RegExp/Promise/generators are not property-bag objects;
     * handing them to xt_json_stringify_object reads their fields as a property
     * table and crashed with an access violation. JSON sees no enumerable own
     * properties, so they serialize as `{}` unless they define `toJSON`. */
    xt_object *object = (xt_object *)XT_GET_PTR(value);
    switch (object->header.kind) {
      case XT_OBJECT_KIND_MAP:
      case XT_OBJECT_KIND_SET:
      case XT_OBJECT_KIND_REGEXP:
      case XT_OBJECT_KIND_PROMISE:
      case XT_OBJECT_KIND_GENERATOR:
      case XT_OBJECT_KIND_ITERATOR:
      case XT_OBJECT_KIND_ASYNC:
        *out = xt_add(*out, xt_string_from_cstr("{}"));
        return 1;
      case XT_OBJECT_KIND_DATE:
        /* Only reachable when `toJSON` was deleted or shadowed: a Date has no
         * enumerable own properties, and reading its struct as a property table
         * is unsafe. */
        *out = xt_add(*out, xt_string_from_cstr("{}"));
        return 1;
      default:
        break;
    }
    xt_json_stringify_object(value, indent, depth, out);
    return 1;
  }
  *out = xt_add(*out, xt_string_from_cstr("null"));
  return 1;
}

/* -- replacer-aware stringify -------------------------------------------- */
/*
 * The replacer overload needs the holder and key of every value, so it gets a
 * separate walk instead of complicating the fast path. It also calls `toJSON`
 * and filters object keys through an array replacer.
 */
typedef struct {
  xt_value replacer;
  xt_value indent;
  xt_value *path;
  uint32_t path_count;
  uint32_t path_capacity;
} xt_json_replacer_context;

static void xt_json_replacer_enter(xt_json_replacer_context *ctx, xt_value value) {
  for (uint32_t i = 0; i < ctx->path_count; i++) {
    if (ctx->path[i] == value) {
      xt_value message = xt_string_from_cstr("Converting circular structure to JSON");
      xt_throw(xt_type_error_ctor(1, &message));
    }
  }
  if (ctx->path_count >= ctx->path_capacity) {
    uint32_t capacity = ctx->path_capacity == 0 ? 16 : ctx->path_capacity * 2;
    xt_value *path = (xt_value *)realloc(ctx->path, sizeof(xt_value) * capacity);
    if (!path) abort();
    ctx->path = path;
    ctx->path_capacity = capacity;
  }
  ctx->path[ctx->path_count++] = value;
}

static void xt_json_replacer_leave(xt_json_replacer_context *ctx) {
  if (ctx->path_count > 0) ctx->path_count--;
}

static void xt_json_replacer_indent(xt_json_replacer_context *ctx, int depth, xt_value *out) {
  xt_json_indent(out, ctx->indent, depth);
}

static int xt_json_replacer_allows(xt_value replacer, xt_value key) {
  if (!XT_IS_ARRAY(replacer)) return 1;
  xt_array *allowed = xt_as_array(replacer);
  for (uint32_t i = 0; i < allowed->length; i++) {
    xt_value item = allowed->items[i];
    if (!XT_IS_STRING(item) && !XT_IS_NUMBER(item)) continue;
    xt_value text = xt_to_string(item);
    xt_string *a = xt_as_string(text);
    xt_string *b = xt_as_string(key);
    if (a && b && xt_string_equals(a, b)) return 1;
  }
  return 0;
}

static int xt_json_replacer_write(xt_json_replacer_context *ctx, xt_value holder, xt_value key,
                                  int depth, xt_value *out);

static int xt_json_replacer_container(xt_json_replacer_context *ctx, xt_value value, int depth,
                                      xt_value *out) {
  xt_json_replacer_enter(ctx, value);
  if (XT_IS_ARRAY(value)) {
    xt_array *array = xt_as_array(value);
    *out = xt_add(*out, xt_string_from_cstr("["));
    for (uint32_t i = 0; i < array->length; i++) {
      if (i > 0) *out = xt_add(*out, xt_string_from_cstr(","));
      xt_json_replacer_indent(ctx, depth + 1, out);
      char keyBuffer[16];
      snprintf(keyBuffer, sizeof(keyBuffer), "%u", i);
      xt_value temporary = xt_string_from_cstr("");
      int wrote = xt_json_replacer_write(ctx, value, xt_string_from_cstr(keyBuffer), depth + 1,
                                         &temporary);
      *out = xt_add(*out, wrote ? temporary : xt_string_from_cstr("null"));
    }
    xt_json_replacer_indent(ctx, depth, out);
    xt_json_replacer_leave(ctx);
    *out = xt_add(*out, xt_string_from_cstr("]"));
    return 1;
  }

  xt_value keys = xt_object_keys(value);
  xt_array *list = xt_as_array(keys);
  *out = xt_add(*out, xt_string_from_cstr("{"));
  int written = 0;
  if (list) {
    for (uint32_t i = 0; i < list->length; i++) {
      xt_value childKey = list->items[i];
      if (!xt_json_replacer_allows(ctx->replacer, childKey)) continue;
      xt_value temporary = xt_string_from_cstr("");
      int wrote = xt_json_replacer_write(ctx, value, childKey, depth + 1, &temporary);
      if (!wrote) continue;
      if (written > 0) *out = xt_add(*out, xt_string_from_cstr(","));
      written++;
      xt_json_replacer_indent(ctx, depth + 1, out);
      *out = xt_add(*out, xt_json_quote(childKey));
      *out = xt_add(*out, xt_string_from_cstr(":"));
      if (xt_json_indented(ctx->indent)) *out = xt_add(*out, xt_string_from_cstr(" "));
      *out = xt_add(*out, temporary);
    }
  }
  xt_json_replacer_indent(ctx, depth, out);
  xt_json_replacer_leave(ctx);
  *out = xt_add(*out, xt_string_from_cstr("}"));
  return 1;
}

static int xt_json_replacer_write(xt_json_replacer_context *ctx, xt_value holder, xt_value key,
                                  int depth, xt_value *out) {
  xt_value value = xt_get(holder, key);
  if (XT_IS_FUNCTION(ctx->replacer)) {
    xt_value args[2] = {key, value};
    value = xt_call_with_this(ctx->replacer, holder, 2, args);
  }
  if (xt_is_date(value)) {
    value = xt_call_method(value, xt_string_from_cstr("toJSON"), 1, &key);
  } else if (XT_IS_ARRAY(value) ||
             (XT_IS_OBJECT(value) &&
              xt_kind_is_object(((xt_object *)XT_GET_PTR(value))->header.kind))) {
    xt_value toJSON = XT_IS_ARRAY(value) ? xt_get(value, xt_string_from_cstr("toJSON"))
                                         : xt_object_get(value, xt_string_from_cstr("toJSON"));
    if (XT_IS_FUNCTION(toJSON)) {
      xt_value args[1] = {key};
      value = xt_call_with_this(toJSON, value, 1, args);
    }
  }
  if (value == XT_UNDEFINED || XT_IS_FUNCTION(value) || xt_is_symbol(value)) return 0;
  if (XT_IS_BIGINT(value)) {
    xt_value message = xt_string_from_cstr("Do not know how to serialize a BigInt");
    xt_throw(xt_type_error_ctor(1, &message));
  }
  if (XT_IS_ARRAY(value)) return xt_json_replacer_container(ctx, value, depth, out);
  if (XT_IS_OBJECT(value)) {
    int kind = ((xt_object *)XT_GET_PTR(value))->header.kind;
    if (kind == XT_OBJECT_KIND_MAP || kind == XT_OBJECT_KIND_SET ||
        kind == XT_OBJECT_KIND_REGEXP || kind == XT_OBJECT_KIND_PROMISE ||
        kind == XT_OBJECT_KIND_GENERATOR || kind == XT_OBJECT_KIND_ITERATOR ||
        kind == XT_OBJECT_KIND_ASYNC) {
      *out = xt_add(*out, xt_string_from_cstr("{}"));
      return 1;
    }
    return xt_json_replacer_container(ctx, value, depth, out);
  }
  return xt_json_stringify_value(value, key, ctx->indent, depth, out);
}

xt_value xt_json_stringify(int32_t argc, xt_value *argv) {
  xt_value value = xt_arg_at(argc, argv, 0);
  if (value == XT_UNDEFINED || XT_IS_FUNCTION(value) || xt_is_symbol(value)) return XT_UNDEFINED;
  /* Signature: stringify(value, replacer, space). The replacer is argv[1] and
   * the indentation is argv[2]; reading argv[1] as `space` silently ignored
   * `JSON.stringify(value, null, 2)`. */
  xt_value indent = xt_json_space_unit(xt_arg_at(argc, argv, 2));
  xt_value replacer = xt_arg_at(argc, argv, 1);
  if (XT_IS_FUNCTION(replacer) || XT_IS_ARRAY(replacer)) {
    xt_json_replacer_context context = {replacer, indent, NULL, 0, 0};
    xt_value wrapper = xt_object_new();
    xt_object_set(wrapper, xt_string_from_cstr(""), value);
    xt_value out = xt_string_from_cstr("");
    int wrote = xt_json_replacer_write(&context, wrapper, xt_string_from_cstr(""), 0, &out);
    free(context.path);
    return wrote ? out : XT_UNDEFINED;
  }
  /* A caught circular-structure error longjmps past xt_json_leave; start every
   * top-level serialization with a clean path. */
  xt_json_path_count = 0;
  xt_value out = xt_string_from_cstr("");
  if (!xt_json_stringify_value(value, xt_string_from_cstr(""), indent, 0, &out)) return XT_UNDEFINED;
  return out;
}
