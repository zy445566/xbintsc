/* -- method dispatch ------------------------------------------------------ */

/* A method that no built-in table recognises must throw, exactly like a
 * missing property called as a function in JavaScript. Returning `undefined`
 * made typos and unimplemented APIs (e.g. `"x".normalize()`) fail silently. */
static _Noreturn void xt_throw_no_method(const char *type, const char *method) {
  char message[256];
  snprintf(message, sizeof(message), "TypeError: %s has no callable method '%s'", type, method);
  xt_value argument = xt_string_from_cstr(message);
  xt_throw(xt_type_error_ctor(1, &argument));
  abort();
}

static xt_value xt_array_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled) {
  *handled = 1;
  if (strcmp(method, "push") == 0) {
    xt_value result = xt_number(0);
    for (int32_t i = 0; i < argc; i++) result = xt_array_push(target, argv[i]);
    if (argc == 0) result = xt_number((double)xt_as_array(target)->length);
    return result;
  }
  if (strcmp(method, "pop") == 0) return xt_array_pop(target);
  if (strcmp(method, "shift") == 0) return xt_array_shift(target);
  if (strcmp(method, "unshift") == 0) return xt_array_unshift(target, argc, argv);
  if (strcmp(method, "join") == 0) return xt_array_join(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "slice") == 0) return xt_array_slice(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "indexOf") == 0) return xt_array_index_of(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1), 0);
  if (strcmp(method, "includes") == 0) return xt_bool(xt_truthy(xt_ne(xt_array_index_of(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1), 1), xt_number(-1))));
  if (strcmp(method, "concat") == 0) return xt_array_concat(target, argc, argv);
  if (strcmp(method, "forEach") == 0) return xt_array_for_each(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "map") == 0) return xt_array_map(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "filter") == 0) return xt_array_filter(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "reduce") == 0) {
    int32_t hasInitial = argc >= 2 ? 1 : 0;
    return xt_array_reduce(target, xt_arg_at(argc, argv, 0), hasInitial, xt_arg_at(argc, argv, 1));
  }
  if (strcmp(method, "reverse") == 0) {
    xt_array *array = xt_as_array(target);
    for (uint32_t i = 0; i + 1 < array->length - i; i++) {
      xt_value tmp = array->items[i];
      array->items[i] = array->items[array->length - 1 - i];
      array->items[array->length - 1 - i] = tmp;
    }
    return target;
  }
  *handled = 0;
  return XT_UNDEFINED;
}

static xt_value xt_string_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled) {
  *handled = 1;
  if (strcmp(method, "charAt") == 0) return xt_string_char_at(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "charCodeAt") == 0) return xt_string_char_code_at(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "codePointAt") == 0) return xt_string_code_point_at_value(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "indexOf") == 0) return xt_string_index_of(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "includes") == 0) return xt_bool(xt_truthy(xt_ne(xt_string_index_of(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1)), xt_number(-1))));
  if (strcmp(method, "slice") == 0) return xt_string_slice(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "substring") == 0) return xt_string_substring(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "substr") == 0) return xt_string_substr(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "split") == 0) return xt_string_split(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "toUpperCase") == 0) return xt_string_case(target, 1);
  if (strcmp(method, "toLowerCase") == 0) return xt_string_case(target, 0);
  if (strcmp(method, "trim") == 0) return xt_string_trim(target);
  if (strcmp(method, "replace") == 0) return xt_string_replace(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "repeat") == 0) return xt_string_repeat(target, xt_arg_at(argc, argv, 0));
  if (strcmp(method, "startsWith") == 0) return xt_string_starts_with(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "endsWith") == 0) return xt_string_ends_with(target, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1));
  if (strcmp(method, "concat") == 0) return xt_string_concat_args(target, argc, argv);
  *handled = 0;
  return XT_UNDEFINED;
}

/* Backing trampoline for `fn.bind(thisArg, ...partial)`: the bound target,
 * `this` value and partial argument array travel in the closure environment. */
static xt_value xt_bound_invoke(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value target = xt_closure_env(env, 0);
  xt_value boundThis = xt_closure_env(env, 1);
  xt_value boundArgs = xt_closure_env(env, 2);
  int32_t boundCount = XT_IS_ARRAY(boundArgs) ? (int32_t)xt_as_array(boundArgs)->length : 0;
  int32_t total = boundCount + argc;
  xt_value *combined = total > 0 ? (xt_value *)malloc(sizeof(xt_value) * (size_t)total) : NULL;
  if (combined) {
    for (int32_t i = 0; i < boundCount; i++) combined[i] = xt_as_array(boundArgs)->items[i];
    for (int32_t i = 0; i < argc; i++) combined[boundCount + i] = argv[i];
  }
  xt_value result = xt_call_with_this(target, boundThis, total, combined);
  free(combined);
  return result;
}

/* Backing trampoline for first-class built-in method values (`arr.map`,
 * `"".slice`, `(1).toFixed`). The value is *unbound*, exactly like JavaScript:
 * the receiver arrives through `this`, so a detached call
 * (`const f = arr.map; f(cb)`) throws, while `arr.map(cb)` and
 * `arr.map?.(cb)` (which pass the receiver) work. The method name lives in
 * environment slot 0. */
static xt_value xt_method_value_invoke(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  xt_value name = xt_closure_env(env, 0);
  if (thisValue == XT_UNDEFINED || thisValue == XT_NULL) {
    const char *method = xt_string_data(name);
    char message[256];
    snprintf(message, sizeof(message),
             "TypeError: Cannot read properties of undefined (reading '%s')",
             method ? method : "method");
    xt_throw(xt_error_from_message(message));
  }
  return xt_call_method(thisValue, name, argc, argv);
}

#define XT_NAME_COUNT(table) (sizeof(table) / sizeof((table)[0]))

typedef struct {
  const char *name;
  int32_t arity;
} xt_method_spec;

static const xt_method_spec XT_ARRAY_METHODS[] = {
  {"push", 1}, {"pop", 0}, {"shift", 0}, {"unshift", 1}, {"join", 1}, {"slice", 2},
  {"indexOf", 1}, {"lastIndexOf", 1}, {"includes", 1}, {"concat", 1}, {"forEach", 1},
  {"map", 1}, {"filter", 1}, {"reduce", 1}, {"reduceRight", 1}, {"reverse", 0},
  {"at", 1}, {"find", 1}, {"findIndex", 1}, {"findLast", 1}, {"findLastIndex", 1},
  {"some", 1}, {"every", 1}, {"sort", 1}, {"flat", 0}, {"flatMap", 1}, {"fill", 1},
  {"copyWithin", 2}, {"splice", 2}, {"toReversed", 0}, {"toSorted", 1}, {"toSpliced", 2},
  {"with", 2}, {"keys", 0}, {"values", 0}, {"entries", 0}, {"toString", 0},
  {"toLocaleString", 0},
};

static const xt_method_spec XT_STRING_METHODS[] = {
  {"charAt", 1}, {"charCodeAt", 1}, {"codePointAt", 1}, {"indexOf", 1}, {"lastIndexOf", 1},
  {"includes", 1}, {"slice", 2}, {"substring", 2}, {"substr", 2}, {"split", 2},
  {"toUpperCase", 0}, {"toLowerCase", 0}, {"trim", 0}, {"trimStart", 0}, {"trimEnd", 0},
  {"replace", 2}, {"replaceAll", 2}, {"repeat", 1}, {"startsWith", 1}, {"endsWith", 1},
  {"concat", 1}, {"at", 1}, {"padStart", 1}, {"padEnd", 1}, {"match", 1}, {"matchAll", 1},
  {"search", 1}, {"localeCompare", 1}, {"normalize", 1}, {"isWellFormed", 0},
  {"toWellFormed", 0}, {"toString", 0}, {"valueOf", 0},
};

static const xt_method_spec XT_NUMBER_METHODS[] = {
  {"toFixed", 1}, {"toPrecision", 1}, {"toExponential", 1}, {"toString", 1},
  {"valueOf", 0}, {"toLocaleString", 0}, {"unref", 0}, {"ref", 0}, {"hasRef", 0},
};

static const xt_method_spec XT_FUNCTION_METHODS[] = {
  {"call", 1}, {"apply", 2}, {"bind", 1}, {"toString", 0},
};

static const xt_method_spec XT_BIGINT_METHODS[] = {
  {"toString", 0}, {"toLocaleString", 0}, {"valueOf", 0},
};

static const xt_method_spec XT_BOOLEAN_METHODS[] = {
  {"toString", 0}, {"valueOf", 0},
};

static const xt_method_spec XT_DATE_METHODS[] = {
  {"getTime", 0}, {"getFullYear", 0}, {"getMonth", 0}, {"getDate", 0}, {"getDay", 0},
  {"getHours", 0}, {"getMinutes", 0}, {"getSeconds", 0}, {"getMilliseconds", 0},
  {"getUTCFullYear", 0}, {"getUTCMonth", 0}, {"getUTCDate", 0}, {"getUTCDay", 0},
  {"getUTCHours", 0}, {"getUTCMinutes", 0}, {"getUTCSeconds", 0}, {"getUTCMilliseconds", 0},
  {"toISOString", 0}, {"toJSON", 1}, {"toString", 0}, {"valueOf", 0},
  {"toLocaleDateString", 0}, {"toLocaleTimeString", 0}, {"toLocaleString", 0},
  {"toDateString", 0}, {"toTimeString", 0}, {"toUTCString", 0},
};

static const xt_method_spec XT_MAP_METHODS[] = {
  {"get", 1}, {"set", 2}, {"has", 1}, {"delete", 1}, {"clear", 0}, {"keys", 0},
  {"values", 0}, {"entries", 0}, {"forEach", 1},
};

static const xt_method_spec XT_SET_METHODS[] = {
  {"add", 1}, {"has", 1}, {"delete", 1}, {"clear", 0}, {"keys", 0}, {"values", 0},
  {"entries", 0}, {"forEach", 1},
};

static const xt_method_spec XT_WEAKMAP_METHODS[] = {
  {"get", 1}, {"set", 2}, {"has", 1}, {"delete", 1},
};

static const xt_method_spec XT_WEAKSET_METHODS[] = {
  {"add", 1}, {"has", 1}, {"delete", 1},
};

static const xt_method_spec XT_WEAKREF_METHODS[] = {
  {"deref", 0},
};

static const xt_method_spec XT_REGEXP_METHODS[] = {
  {"test", 1}, {"exec", 1}, {"toString", 0},
};

static const xt_method_spec XT_PROMISE_METHODS[] = {
  {"then", 2}, {"catch", 1}, {"finally", 1},
};

static const xt_method_spec XT_ERROR_METHODS[] = {
  {"toString", 0},
};

static const xt_method_spec XT_GENERATOR_METHODS[] = {
  {"next", 1}, {"return", 1}, {"throw", 1},
};

static const xt_method_spec XT_SYMBOL_METHODS[] = {
  {"toString", 0}, {"valueOf", 0},
};

static int xt_method_lookup(const xt_method_spec *specs, size_t count, const char *method, int32_t *arity) {
  for (size_t i = 0; i < count; i++) {
    if (strcmp(method, specs[i].name) == 0) {
      if (arity) *arity = specs[i].arity;
      return 1;
    }
  }
  return 0;
}

xt_value xt_method_value(xt_value target, xt_value name) {
  if (!XT_IS_STRING(name)) return XT_UNDEFINED;
  const char *method = xt_string_data(name);
  if (!method) return XT_UNDEFINED;
  int32_t arity = 0;
  int known = 0;
  if (XT_IS_ARRAY(target)) {
    known = xt_method_lookup(XT_ARRAY_METHODS, XT_NAME_COUNT(XT_ARRAY_METHODS), method, &arity);
  } else if (XT_IS_STRING(target)) {
    known = xt_method_lookup(XT_STRING_METHODS, XT_NAME_COUNT(XT_STRING_METHODS), method, &arity);
  } else if (XT_IS_FUNCTION(target)) {
    known = xt_method_lookup(XT_FUNCTION_METHODS, XT_NAME_COUNT(XT_FUNCTION_METHODS), method, &arity);
  } else if (XT_IS_BIGINT(target)) {
    known = xt_method_lookup(XT_BIGINT_METHODS, XT_NAME_COUNT(XT_BIGINT_METHODS), method, &arity);
  } else if (XT_IS_NUMBER(target)) {
    known = xt_method_lookup(XT_NUMBER_METHODS, XT_NAME_COUNT(XT_NUMBER_METHODS), method, &arity);
  } else if (target == XT_TRUE || target == XT_FALSE) {
    known = xt_method_lookup(XT_BOOLEAN_METHODS, XT_NAME_COUNT(XT_BOOLEAN_METHODS), method, &arity);
  } else if (XT_IS_OBJECT(target)) {
    int kind = ((xt_object *)XT_GET_PTR(target))->header.kind;
    if (kind == XT_OBJECT_KIND_DATE) {
      known = xt_method_lookup(XT_DATE_METHODS, XT_NAME_COUNT(XT_DATE_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_MAP) {
      known = xt_method_lookup(XT_MAP_METHODS, XT_NAME_COUNT(XT_MAP_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_SET) {
      known = xt_method_lookup(XT_SET_METHODS, XT_NAME_COUNT(XT_SET_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_WEAK_MAP) {
      known = xt_method_lookup(XT_WEAKMAP_METHODS, XT_NAME_COUNT(XT_WEAKMAP_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_WEAK_SET) {
      known = xt_method_lookup(XT_WEAKSET_METHODS, XT_NAME_COUNT(XT_WEAKSET_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_WEAK_REF) {
      known = xt_method_lookup(XT_WEAKREF_METHODS, XT_NAME_COUNT(XT_WEAKREF_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_REGEXP) {
      known = xt_method_lookup(XT_REGEXP_METHODS, XT_NAME_COUNT(XT_REGEXP_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_PROMISE) {
      known = xt_method_lookup(XT_PROMISE_METHODS, XT_NAME_COUNT(XT_PROMISE_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_ERROR) {
      known = xt_method_lookup(XT_ERROR_METHODS, XT_NAME_COUNT(XT_ERROR_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_GENERATOR) {
      known = xt_method_lookup(XT_GENERATOR_METHODS, XT_NAME_COUNT(XT_GENERATOR_METHODS), method, &arity);
    } else if (kind == XT_OBJECT_KIND_SYMBOL) {
      known = xt_method_lookup(XT_SYMBOL_METHODS, XT_NAME_COUNT(XT_SYMBOL_METHODS), method, &arity);
    }
  }
  if (!known) return XT_UNDEFINED;
  xt_value env[1];
  env[0] = name;
  xt_value closure = xt_closure_new((void *)xt_method_value_invoke, 1, env);
  xt_function_set_metadata(closure, name, arity);
  return closure;
}

/* -- prototype method values ---------------------------------------------- */

/*
 * `Map.prototype.get`, `String.prototype.slice`, `Promise.prototype.then` are
 * ordinary values in JavaScript, and libraries uncurry them:
 *
 *     const get = Map.prototype.get.bind(cache);
 *     const toLower = Function.call.bind(String.prototype.toLowerCase);
 *
 * Instances already expose their methods through `xt_method_value` (keyed by
 * the receiver's kind), but a prototype object is a plain object, so the lookup
 * found nothing and `.bind` was read from `undefined`. Install the same table
 * on the prototype as unbound closures; the receiver then arrives through
 * `this`, exactly like the specification.
 *
 * `kind` is the constructor name the prototype belongs to.
 */
static const xt_method_spec *xt_proto_method_specs(const char *kind, size_t *count) {
  if (!kind) return NULL;
#define XT_PROTO_SPECS(name, table)                              \
  if (strcmp(kind, name) == 0) {                                 \
    *count = XT_NAME_COUNT(table);                               \
    return table;                                                \
  }
  XT_PROTO_SPECS("Array", XT_ARRAY_METHODS)
  XT_PROTO_SPECS("String", XT_STRING_METHODS)
  XT_PROTO_SPECS("Function", XT_FUNCTION_METHODS)
  XT_PROTO_SPECS("BigInt", XT_BIGINT_METHODS)
  XT_PROTO_SPECS("Number", XT_NUMBER_METHODS)
  XT_PROTO_SPECS("Boolean", XT_BOOLEAN_METHODS)
  XT_PROTO_SPECS("Date", XT_DATE_METHODS)
  XT_PROTO_SPECS("Map", XT_MAP_METHODS)
  XT_PROTO_SPECS("Set", XT_SET_METHODS)
  XT_PROTO_SPECS("WeakMap", XT_WEAKMAP_METHODS)
  XT_PROTO_SPECS("WeakSet", XT_WEAKSET_METHODS)
  XT_PROTO_SPECS("WeakRef", XT_WEAKREF_METHODS)
  XT_PROTO_SPECS("RegExp", XT_REGEXP_METHODS)
  XT_PROTO_SPECS("Promise", XT_PROMISE_METHODS)
  XT_PROTO_SPECS("Error", XT_ERROR_METHODS)
  XT_PROTO_SPECS("Symbol", XT_SYMBOL_METHODS)
  XT_PROTO_SPECS("Generator", XT_GENERATOR_METHODS)
#undef XT_PROTO_SPECS
  return NULL;
}

void xt_install_proto_methods(xt_value proto, const char *kind) {
  size_t count = 0;
  const xt_method_spec *specs = xt_proto_method_specs(kind, &count);
  if (!specs || !XT_IS_OBJECT(proto)) return;
  for (size_t i = 0; i < count; i++) {
    xt_value name = xt_string_from_cstr(specs[i].name);
    xt_value closure = xt_closure_new((void *)xt_method_value_invoke, 1, &name);
    xt_function_set_metadata(closure, name, specs[i].arity);
    xt_object_set(proto, name, closure);
  }
}

/* `Function.prototype[Symbol.hasInstance]`: `ctor[Symbol.hasInstance](value)`
 * and `value instanceof ctor` share one implementation. */
static xt_value xt_function_has_instance(xt_value thisValue, xt_value env, int32_t argc,
                                         xt_value *argv) {
  (void)env;
  if (argc < 1) return xt_bool(0);
  return xt_instance_of(argv[0], thisValue);
}

xt_value xt_function_has_instance_method(void) {
  static xt_value cached = 0;
  if (cached == 0) {
    /* Root the slot before the first allocation. A lazy getter that stores into
     * a static and only registers it afterwards loses the value to a collection
     * that runs while building it: the static is not on the stack, so the
     * collector never sees the new method. Building it allocates its name
     * string, which is exactly such a collection point. */
    xt_gc_add_root(&cached);
    cached = xt_closure_new((void *)xt_function_has_instance, 0, NULL);
    xt_function_set_metadata(cached, xt_string_from_cstr("[Symbol.hasInstance]"), 1);
  }
  return cached;
}

/* Source text is not retained, so a function's `toString()` reports a
 * native-style representation of its name. */
static xt_value xt_function_source_text(xt_value target) {
  xt_function *self = (xt_function *)XT_GET_PTR(target);
  const char *selfName = self->name ? xt_string_bytes(self->name) : "";
  char buffer[256];
  snprintf(buffer, sizeof(buffer), "function %s() { [native code] }", selfName);
  return xt_string_from_cstr(buffer);
}

xt_value xt_call_method(xt_value target, xt_value name, int32_t argc, xt_value *argv) {
  /* A symbol-named method (`obj[Symbol.iterator]()`) is never a built-in, so
   * resolve it as an ordinary property and call it with `target` as `this`. */
  if (xt_is_symbol(name)) {
    if (target == XT_UNDEFINED || target == XT_NULL) {
      xt_throw(xt_error_from_message("TypeError: Cannot read properties of null (reading a Symbol)"));
    }
    xt_value fn = xt_get(target, name);
    if (XT_IS_FUNCTION(fn)) return xt_call_with_this(fn, target, argc, argv);
    return XT_UNDEFINED;
  }
  const char *method = xt_string_data(name);
  if (!method) {
    /* A computed non-string key (`arr[0]()`, `table[someKey]()` where the key
     * is not a string) resolves like a property read followed by a call with
     * `target` as `this`, instead of silently returning undefined. */
    xt_value fn = xt_get(target, name);
    if (XT_IS_FUNCTION(fn)) return xt_call_with_this(fn, target, argc, argv);
    xt_throw(xt_error_from_message("TypeError: value at computed index is not a function"));
    return XT_UNDEFINED;
  }
  if (target == XT_UNDEFINED || target == XT_NULL) {
    const char *base = target == XT_NULL ? "null" : "undefined";
    char message[256];
    snprintf(message, sizeof(message),
             "TypeError: Cannot read properties of %s (reading '%s')", base, method);
    xt_throw(xt_error_from_message(message));
  }
  int handled = 0;
  if (xt_is_symbol(target)) {
    if (strcmp(method, "toString") == 0) return xt_symbol_to_string(target);
    if (strcmp(method, "valueOf") == 0) return target;
    xt_throw_no_method("symbol", method);
  }
  if (XT_IS_OBJECT(target)) {
    xt_object *obj = (xt_object *)XT_GET_PTR(target);
    int kind = obj->header.kind;
    if (kind == XT_OBJECT_KIND_PROMISE) {
      xt_value result = xt_promise_method(target, method, argc, argv, &handled);
      if (handled) return result;
    }
    if (kind == XT_OBJECT_KIND_ERROR && strcmp(method, "toString") == 0) {
      return xt_error_to_string(target);
    }
    if (kind == XT_OBJECT_KIND_GENERATOR) {
      if (strcmp(method, "next") == 0) return xt_generator_next(target, xt_arg_at(argc, argv, 0));
      if (strcmp(method, "throw") == 0) return xt_generator_throw(target, xt_arg_at(argc, argv, 0));
      if (strcmp(method, "return") == 0) return xt_generator_return(target, xt_arg_at(argc, argv, 0));
    }
    if (kind != XT_OBJECT_KIND_OBJECT && kind != XT_OBJECT_KIND_FUNCTION) {
      xt_value result = xt_ext_container_method(target, method, argc, argv, &handled);
      if (handled) return result;
      /* Containers keep their methods in dedicated C dispatch tables, but
       * still inherit `Object.prototype` (`new Map().toString()`). */
      xt_value inherited = xt_get(target, name);
      if (XT_IS_FUNCTION(inherited)) return xt_call_with_this(inherited, target, argc, argv);
    }
    xt_value fn = xt_object_get(target, name);
    if (XT_IS_FUNCTION(fn)) return xt_call_with_this(fn, target, argc, argv);
    xt_value result = xt_ext_object_method(target, method, argc, argv, &handled);
    if (handled) return result;
    /* Inherited Object.prototype methods on containers without a property bag
     * (`new Map().toString()`, ...). */
    xt_value inherited = xt_get(target, name);
    if (XT_IS_FUNCTION(inherited)) return xt_call_with_this(inherited, target, argc, argv);
    {
      char message[256];
      snprintf(message, sizeof(message), "TypeError: object has no callable method '%s'", method);
      xt_throw(xt_error_from_message(message));
    }
    return XT_UNDEFINED;
  }
  if (XT_IS_FUNCTION(target)) {
    /* Function prototype methods, resolved before the property bag. */
    if (strcmp(method, "call") == 0) {
      return xt_call_with_this(target, xt_arg_at(argc, argv, 0),
                               argc > 0 ? argc - 1 : 0, argc > 0 ? argv + 1 : NULL);
    }
    if (strcmp(method, "apply") == 0) {
      xt_value thisArg = xt_arg_at(argc, argv, 0);
      xt_value args = xt_arg_at(argc, argv, 1);
      if (XT_IS_ARRAY(args)) {
        xt_array *array = xt_as_array(args);
        return xt_call_with_this(target, thisArg, (int32_t)array->length, array->items);
      }
      return xt_call_with_this(target, thisArg, 0, NULL);
    }
    if (strcmp(method, "bind") == 0) {
      xt_value env[3];
      env[0] = target;
      env[1] = xt_arg_at(argc, argv, 0);
      env[2] = argc > 1 ? xt_array_new(argc - 1, argv + 1) : xt_array_new(0, NULL);
      xt_value bound = xt_closure_new((void *)xt_bound_invoke, 3, env);
      /* Bound functions report `name` as "bound <target>" and reduce `length`
       * by the number of pre-bound arguments, like the specification. */
      xt_function *targetFn = (xt_function *)XT_GET_PTR(target);
      const char *base = targetFn->name ? xt_string_bytes(targetFn->name) : "";
      char boundName[256];
      snprintf(boundName, sizeof(boundName), "bound %s", base);
      int32_t prebound = argc > 1 ? argc - 1 : 0;
      int32_t arity = targetFn->arity >= 0 ? targetFn->arity - prebound : 0;
      if (arity < 0) arity = 0;
      xt_function_set_metadata(bound, xt_string_from_cstr(boundName), arity);
      return bound;
    }
    xt_value fn = xt_object_get(target, name);
    if (XT_IS_FUNCTION(fn)) {
      /* `fn.toString()` resolves to `Function.prototype.toString`, whose body
       * dispatches back through this function (`xt_method_value_invoke` →
       * `xt_call_method`) — calling it would recurse until the stack dies.
       * Recognise the prototype's own method and answer the native-style
       * source here; a function's own `toString` still takes the normal path. */
      if (strcmp(method, "toString") == 0 && fn == xt_object_get(xt_function_prototype(), name)) {
        return xt_function_source_text(target);
      }
      return xt_call_with_this(fn, target, argc, argv);
    }
    /* Statics of a first-class built-in constructor (`const A = Array;
     * A.isArray(x)`). */
    xt_value builtinStatic = xt_builtin_static_value(target, name);
    if (builtinStatic != XT_UNDEFINED) {
      if (XT_IS_FUNCTION(builtinStatic)) return xt_call_with_this(builtinStatic, target, argc, argv);
      return builtinStatic;
    }
    if (strcmp(method, "toString") == 0) return xt_function_source_text(target);
    {
      char message[256];
      snprintf(message, sizeof(message), "TypeError: function has no callable method '%s'", method);
      xt_throw(xt_error_from_message(message));
    }
    return XT_UNDEFINED;
  }
  if (XT_IS_ARRAY(target)) {
    xt_value result = xt_ext_array_method(target, method, argc, argv, &handled);
    if (handled) return result;
    result = xt_array_method(target, method, argc, argv, &handled);
    if (handled) return result;
    xt_throw_no_method("array", method);
  }
  if (XT_IS_STRING(target)) {
    xt_value result = xt_ext_string_method(target, method, argc, argv, &handled);
    if (handled) return result;
    result = xt_string_method(target, method, argc, argv, &handled);
    if (handled) return result;
    xt_throw_no_method("string", method);
  }
  if (XT_IS_BIGINT(target)) {
    xt_value result = xt_bigint_method(target, method, argc, argv, &handled);
    if (handled) return result;
    xt_throw_no_method("bigint", method);
  }
  if (XT_IS_NUMBER(target)) {
    xt_value result = xt_ext_number_method(target, method, argc, argv, &handled);
    if (handled) return result;
    xt_throw_no_method("number", method);
  }
  if (target == XT_TRUE || target == XT_FALSE) {
    if (strcmp(method, "toString") == 0) return target == XT_TRUE ? xt_string_from_cstr("true") : xt_string_from_cstr("false");
    if (strcmp(method, "valueOf") == 0) return target;
    xt_throw_no_method("boolean", method);
  }
  xt_throw_no_method("value", method);
}

