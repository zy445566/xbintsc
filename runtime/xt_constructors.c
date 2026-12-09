/*
 * xbintsc runtime - built-in constructors as first-class values.
 *
 * `Array`, `Object`, `Map`, the Error family, typed arrays and the other
 * globals were previously only recognised by name in the code generator. This
 * unit turns them into ordinary function values:
 *
 *     const A = Array;
 *     const a = new A(1, 2, 3);
 *     A.isArray(a);              // statics travel with the value
 *     a instanceof A;            // prototype chain, not the name
 *
 * Every constructor is cached (and registered as a GC root), has metadata
 * (`name` / `length`), a `prototype` object and a `builtin_name` that the
 * property path uses to resolve statics.
 */

#include "rt_internal.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Defined in xt_weak.c; FinalizationRegistry is a no-op registration table. */
xt_value xt_finalization_registry_ctor(int32_t argc, xt_value *argv);

/* TextEncoder / TextDecoder (xt_text_codec.c) and URLSearchParams (xt_url.c)
 * have no public header of their own: the code generator calls them through IR
 * declarations, and the first-class constructor table needs them here. */
xt_value xt_text_encoder_ctor(int32_t argc, xt_value *argv);
xt_value xt_text_decoder_ctor(int32_t argc, xt_value *argv);
xt_value xt_url_search_params_ctor(int32_t argc, xt_value *argv);

/* -- constructor table ---------------------------------------------------- */

/* Prototypes owned by the Web Streams runtime (xt_streams.c). */
xt_value xt_stream_readable_proto(void);
xt_value xt_stream_writable_proto(void);
xt_value xt_stream_transform_proto(void);
xt_value xt_stream_count_strategy_proto(void);
xt_value xt_stream_byte_strategy_proto(void);
xt_value xt_readable_stream_ctor(int32_t argc, xt_value *argv);
xt_value xt_writable_stream_ctor(int32_t argc, xt_value *argv);
xt_value xt_transform_stream_ctor(int32_t argc, xt_value *argv);
xt_value xt_count_queuing_strategy_ctor(int32_t argc, xt_value *argv);
xt_value xt_byte_length_queuing_strategy_ctor(int32_t argc, xt_value *argv);
xt_value xt_text_encoder_stream_ctor(int32_t argc, xt_value *argv);
xt_value xt_text_decoder_stream_ctor(int32_t argc, xt_value *argv);
/* DataView's constructor and ArrayBuffer's statics live with the ArrayBuffer
 * implementation; the proxy constructor lives with its hooks. */
xt_value xt_data_view_ctor(int32_t argc, xt_value *argv);
xt_value xt_proxy_ctor(int32_t argc, xt_value *argv);
xt_value xt_array_buffer_static(xt_value method, int32_t argc, xt_value *argv);
int xt_streams_has_static(const char *name, const char *method);
xt_value xt_streams_static(xt_value name, int32_t argc, xt_value *argv);

enum {
  XT_PROTO_OBJECT,
  XT_PROTO_ARRAY,
  XT_PROTO_FUNCTION,
  XT_PROTO_PLAIN,
  XT_PROTO_ERROR,
  XT_PROTO_TYPED,
  XT_PROTO_READABLE_STREAM,
  XT_PROTO_WRITABLE_STREAM,
  XT_PROTO_TRANSFORM_STREAM,
  XT_PROTO_COUNT_STRATEGY,
  XT_PROTO_BYTE_STRATEGY,
  XT_PROTO_ABORT_CONTROLLER,
  XT_PROTO_ABORT_SIGNAL,
  XT_PROTO_HEADERS,
  XT_PROTO_RESPONSE
};

typedef struct {
  const char *name;
  int32_t arity;
  int32_t prototype;
} xt_ctor_spec;

#define XT_CTOR_SPECS(X)                                                       \
  X(Array, 1, XT_PROTO_ARRAY)                                              \
  X(Object, 1, XT_PROTO_OBJECT)                                            \
  X(Function, 1, XT_PROTO_FUNCTION)                                        \
  X(Map, 0, XT_PROTO_PLAIN)                                                \
  X(Set, 0, XT_PROTO_PLAIN)                                                \
  X(WeakMap, 0, XT_PROTO_PLAIN)                                            \
  X(WeakSet, 0, XT_PROTO_PLAIN)                                            \
  X(WeakRef, 1, XT_PROTO_PLAIN)                                            \
  X(FinalizationRegistry, 1, XT_PROTO_PLAIN)                               \
  X(Date, 7, XT_PROTO_PLAIN)                                               \
  X(RegExp, 2, XT_PROTO_PLAIN)                                             \
  X(Promise, 1, XT_PROTO_PLAIN)                                            \
  X(Uint8Array, 3, XT_PROTO_TYPED)                                        \
  X(Int8Array, 3, XT_PROTO_TYPED)                                         \
  X(Uint8ClampedArray, 3, XT_PROTO_TYPED)                                 \
  X(Uint16Array, 3, XT_PROTO_TYPED)                                       \
  X(Int16Array, 3, XT_PROTO_TYPED)                                        \
  X(Uint32Array, 3, XT_PROTO_TYPED)                                       \
  X(Int32Array, 3, XT_PROTO_TYPED)                                        \
  X(Float32Array, 3, XT_PROTO_TYPED)                                      \
  X(Float64Array, 3, XT_PROTO_TYPED)                                      \
  X(Error, 1, XT_PROTO_ERROR)                                             \
  X(TypeError, 1, XT_PROTO_ERROR)                                         \
  X(RangeError, 1, XT_PROTO_ERROR)                                        \
  X(SyntaxError, 1, XT_PROTO_ERROR)                                       \
  X(ReferenceError, 1, XT_PROTO_ERROR)                                    \
  X(EvalError, 1, XT_PROTO_ERROR)                                         \
  X(URIError, 1, XT_PROTO_ERROR)                                          \
  X(AggregateError, 2, XT_PROTO_ERROR)                                    \
  X(Number, 1, XT_PROTO_PLAIN)                                            \
  X(String, 1, XT_PROTO_PLAIN)                                            \
  X(Boolean, 1, XT_PROTO_PLAIN)                                           \
  X(BigInt, 1, XT_PROTO_PLAIN)                                            \
  X(Symbol, 0, XT_PROTO_PLAIN)                                             \
  X(ReadableStream, 0, XT_PROTO_READABLE_STREAM)                           \
  X(WritableStream, 0, XT_PROTO_WRITABLE_STREAM)                           \
  X(TransformStream, 0, XT_PROTO_TRANSFORM_STREAM)                         \
  X(CountQueuingStrategy, 1, XT_PROTO_COUNT_STRATEGY)                      \
  X(ByteLengthQueuingStrategy, 1, XT_PROTO_BYTE_STRATEGY)                  \
  X(TextEncoderStream, 0, XT_PROTO_TRANSFORM_STREAM)                       \
  X(TextDecoderStream, 0, XT_PROTO_TRANSFORM_STREAM)                       \
  X(AbortController, 0, XT_PROTO_ABORT_CONTROLLER)                         \
  X(AbortSignal, 0, XT_PROTO_ABORT_SIGNAL)                                 \
  X(Headers, 1, XT_PROTO_HEADERS)                                          \
  X(Response, 2, XT_PROTO_RESPONSE)                                        \
  X(ArrayBuffer, 1, XT_PROTO_PLAIN)                                        \
  X(DataView, 1, XT_PROTO_PLAIN)                                           \
  X(DOMException, 2, XT_PROTO_PLAIN)                                       \
  X(TextEncoder, 0, XT_PROTO_PLAIN)                                        \
  X(TextDecoder, 2, XT_PROTO_PLAIN)                                        \
  X(URL, 2, XT_PROTO_PLAIN)                                                \
  X(URLSearchParams, 1, XT_PROTO_PLAIN)                                    \
  X(Proxy, 2, XT_PROTO_PLAIN)

#define XT_CTOR_ENUM(name, arity, proto) XT_CTOR_##name,
enum { XT_CTOR_SPECS(XT_CTOR_ENUM) XT_CTOR_COUNT };
#undef XT_CTOR_ENUM

#define XT_CTOR_ENTRY(name, arity, proto) {#name, arity, proto},
static const xt_ctor_spec XT_CTOR_TABLE[XT_CTOR_COUNT] = {XT_CTOR_SPECS(XT_CTOR_ENTRY)};
#undef XT_CTOR_ENTRY

static xt_value xt_ctor_cache[XT_CTOR_COUNT];
static xt_value xt_ctor_plain_protos[XT_CTOR_COUNT];
static int xt_ctor_cache_ready = 0;

static void xt_ctor_cache_init(void) {
  if (xt_ctor_cache_ready) return;
  xt_ctor_cache_ready = 1;
  xt_gc_add_root_range(xt_ctor_cache, XT_CTOR_COUNT);
  xt_gc_add_root_range(xt_ctor_plain_protos, XT_CTOR_COUNT);
  for (int i = 0; i < XT_CTOR_COUNT; i++) {
    xt_ctor_cache[i] = XT_UNDEFINED;
    xt_ctor_plain_protos[i] = XT_UNDEFINED;
  }
}

static int xt_ctor_index(const char *name) {
  if (!name) return -1;
  for (int i = 0; i < XT_CTOR_COUNT; i++) {
    if (strcmp(XT_CTOR_TABLE[i].name, name) == 0) return i;
  }
  return -1;
}

/* -- construction --------------------------------------------------------- */

static int xt_ctor_is_typed_array(const char *name) {
  int index = xt_ctor_index(name);
  return index >= XT_CTOR_Uint8Array && index <= XT_CTOR_Float64Array;
}

static int xt_ctor_is_error(const char *name) {
  static const char *const names[] = {
      "Error",     "TypeError", "RangeError",  "SyntaxError",
      "ReferenceError", "EvalError", "URIError", "AggregateError",
  };
  for (size_t i = 0; i < sizeof(names) / sizeof(names[0]); i++) {
    if (strcmp(name, names[i]) == 0) return 1;
  }
  return 0;
}

xt_value xt_array_ctor(int32_t argc, xt_value *argv) {
  /* `Array(3)` allocates a length-3 array; any other argument list becomes the
   * elements. */
  if (argc == 1 && XT_IS_NUMBER(argv[0])) {
    double length = xt_to_number(argv[0]);
    if (!(length >= 0) || floor(length) != length || length > 4294967295.0) {
      xt_throw(xt_error_from_message("RangeError: Invalid array length"));
      return XT_UNDEFINED;
    }
    xt_value array = xt_array_new(0, NULL);
    if (length > 0) xt_array_set(array, xt_number(length - 1), XT_UNDEFINED);
    return array;
  }
  return xt_array_new(argc, argv);
}

xt_value xt_object_ctor(int32_t argc, xt_value *argv) {
  if (argc == 0) return xt_object_new();
  xt_value value = argv[0];
  if (value == XT_UNDEFINED || value == XT_NULL) return xt_object_new();
  /* `Object(value)` returns the object unchanged. Primitives are not boxed in
   * this runtime, so they pass through like `new Object(primitive)` did. */
  return value;
}

/* `DOMException(message, name)`: the web-platform exception every `fetch` /
 * WebSocket rejection uses. It is not an Error subclass in the platform, but
 * it carries `name`, `message` and the legacy numeric `code`. Libraries extend
 * it (`class WebSocketError extends DOMException`), so it is a first-class
 * constructor with a real prototype. */
xt_value xt_dom_exception_ctor(int32_t argc, xt_value *argv) {
  xt_value ctor = xt_builtin_constructor(xt_string_from_cstr("DOMException"));
  xt_value proto = ctor != XT_UNDEFINED ? xt_function_get_prototype(ctor) : XT_UNDEFINED;
  xt_value object = proto != XT_UNDEFINED ? xt_object_new_with_proto(proto) : xt_object_new();
  xt_value message = argc > 0 && argv[0] != XT_UNDEFINED ? xt_to_string(argv[0]) : xt_string_from_cstr("");
  xt_value name = argc > 1 && argv[1] != XT_UNDEFINED ? xt_to_string(argv[1]) : xt_string_from_cstr("Error");
  xt_object_set(object, xt_string_from_cstr("message"), message);
  xt_object_set(object, xt_string_from_cstr("name"), name);
  xt_object_set(object, xt_string_from_cstr("code"), xt_number(0));
  return object;
}

static xt_value xt_builtin_ctor_call(const char *name, int32_t argc, xt_value *argv) {
  xt_value nameValue = xt_string_from_cstr(name);
  if (strcmp(name, "Array") == 0) return xt_array_ctor(argc, argv);
  if (strcmp(name, "Object") == 0) return xt_object_ctor(argc, argv);
  if (strcmp(name, "Function") == 0) {
    /* xbintsc has no dynamic code evaluation, and returning an empty closure
     * silently is worse than failing: libraries detect an eval-capable
     * environment with `try { new Function("return 1")() } catch`, then
     * generate a validator from source and call the result. TypeBox does
     * exactly that (undici -> typebox), and the empty function left its
     * generated check `undefined`. Throwing makes the detection take its
     * non-eval path. */
    xt_throw(xt_error_from_message(
        "Error: the Function constructor is not supported (dynamic code evaluation is unavailable)"));
    return XT_UNDEFINED;
  }
  if (strcmp(name, "Map") == 0) return xt_map_ctor(argc, argv);
  if (strcmp(name, "Set") == 0) return xt_set_ctor(argc, argv);
  if (strcmp(name, "WeakMap") == 0) return xt_weak_map_ctor(argc, argv);
  if (strcmp(name, "WeakSet") == 0) return xt_weak_set_ctor(argc, argv);
  if (strcmp(name, "WeakRef") == 0) return xt_weak_ref_ctor(argc, argv);
  if (strcmp(name, "FinalizationRegistry") == 0) return xt_finalization_registry_ctor(argc, argv);
  if (strcmp(name, "Date") == 0) return xt_date_ctor(argc, argv);
  if (strcmp(name, "RegExp") == 0) return xt_regexp_ctor(argc, argv);
  if (strcmp(name, "Promise") == 0) return xt_promise_ctor(argc, argv);
  if (strcmp(name, "Number") == 0) return xt_number_ctor(argc, argv);
  if (strcmp(name, "String") == 0) return xt_string_ctor(argc, argv);
  if (strcmp(name, "Boolean") == 0) return xt_boolean_ctor(argc, argv);
  if (strcmp(name, "BigInt") == 0) return xt_bigint_ctor(argc, argv);
  if (strcmp(name, "Symbol") == 0) return xt_symbol(argc, argv);
  if (strcmp(name, "ReadableStream") == 0) return xt_readable_stream_ctor(argc, argv);
  if (strcmp(name, "WritableStream") == 0) return xt_writable_stream_ctor(argc, argv);
  if (strcmp(name, "TransformStream") == 0) return xt_transform_stream_ctor(argc, argv);
  if (strcmp(name, "CountQueuingStrategy") == 0) return xt_count_queuing_strategy_ctor(argc, argv);
  if (strcmp(name, "ByteLengthQueuingStrategy") == 0) return xt_byte_length_queuing_strategy_ctor(argc, argv);
  if (strcmp(name, "TextEncoderStream") == 0) return xt_text_encoder_stream_ctor(argc, argv);
  if (strcmp(name, "TextDecoderStream") == 0) return xt_text_decoder_stream_ctor(argc, argv);
  if (strcmp(name, "AbortController") == 0) return xt_abort_controller_ctor(argc, argv);
  if (strcmp(name, "AbortSignal") == 0) return xt_abort_signal_ctor(argc, argv);
  if (strcmp(name, "Headers") == 0) return xt_headers_ctor(argc, argv);
  if (strcmp(name, "Response") == 0) return xt_response_ctor(argc, argv);
  if (strcmp(name, "ArrayBuffer") == 0) return xt_array_buffer_ctor(argc, argv);
  if (strcmp(name, "DataView") == 0) return xt_data_view_ctor(argc, argv);
  if (strcmp(name, "DOMException") == 0) return xt_dom_exception_ctor(argc, argv);
  if (strcmp(name, "TextEncoder") == 0) return xt_text_encoder_ctor(argc, argv);
  if (strcmp(name, "TextDecoder") == 0) return xt_text_decoder_ctor(argc, argv);
  if (strcmp(name, "URL") == 0) return xt_url_ctor(argc, argv);
  if (strcmp(name, "URLSearchParams") == 0) return xt_url_search_params_ctor(argc, argv);
  if (strcmp(name, "Proxy") == 0) return xt_proxy_ctor(argc, argv);
  if (xt_ctor_is_typed_array(name)) return xt_typed_array_ctor_by_name(nameValue, argc, argv);
  if (xt_ctor_is_error(name)) return xt_error_ctor_by_name(nameValue, argc, argv);
  return XT_UNDEFINED;
}

/* The closure body of every first-class constructor. The name travels in
 * environment slot 0. */
static xt_value xt_builtin_ctor_invoke(xt_value thisValue, xt_value env, int32_t argc,
                                       xt_value *argv) {
  (void)thisValue;
  xt_value nameValue = xt_closure_env(env, 0);
  const char *name = xt_string_data(nameValue);
  if (!name) return XT_UNDEFINED;
  return xt_builtin_ctor_call(name, argc, argv);
}

/* -- prototypes ----------------------------------------------------------- */

static xt_value xt_ctor_prototype(int index, xt_value nameValue) {
  const xt_ctor_spec *spec = &XT_CTOR_TABLE[index];
  switch (spec->prototype) {
    case XT_PROTO_OBJECT:
      return xt_object_prototype();
    case XT_PROTO_ARRAY:
      return xt_array_prototype();
    case XT_PROTO_FUNCTION:
      return xt_function_prototype();
    case XT_PROTO_ERROR:
      return xt_error_prototype(nameValue);
    case XT_PROTO_TYPED:
      return xt_typed_array_prototype(nameValue);
    case XT_PROTO_READABLE_STREAM:
      return xt_stream_readable_proto();
    case XT_PROTO_WRITABLE_STREAM:
      return xt_stream_writable_proto();
    case XT_PROTO_TRANSFORM_STREAM:
      return xt_stream_transform_proto();
    case XT_PROTO_COUNT_STRATEGY:
      return xt_stream_count_strategy_proto();
    case XT_PROTO_BYTE_STRATEGY:
      return xt_stream_byte_strategy_proto();
    case XT_PROTO_ABORT_CONTROLLER:
      return xt_web_abort_controller_proto();
    case XT_PROTO_ABORT_SIGNAL:
      return xt_web_abort_signal_proto();
    case XT_PROTO_HEADERS:
      return xt_web_headers_proto();
    case XT_PROTO_RESPONSE:
      return xt_web_response_proto();
    case XT_PROTO_PLAIN:
    default:
      if (xt_ctor_plain_protos[index] == XT_UNDEFINED) {
        xt_ctor_plain_protos[index] = xt_object_new();
        /* `Map.prototype.get`, `String.prototype.slice`, ... are ordinary
         * values; libraries bind them (`Map.prototype.get.bind(map)`). */
        xt_install_proto_methods(xt_ctor_plain_protos[index], spec->name);
        /* `X.prototype[Symbol.iterator]` is a method value too, and libraries
         * uncurry it. Map / Set / String store it in C rather than in a
         * property bag, so install the stable method here. */
        if (strcmp(spec->name, "Map") == 0) {
          xt_object_set(xt_ctor_plain_protos[index], xt_symbol_well_known("iterator"),
                        xt_map_iterator_method_value());
        } else if (strcmp(spec->name, "Set") == 0) {
          xt_object_set(xt_ctor_plain_protos[index], xt_symbol_well_known("iterator"),
                        xt_set_iterator_method_value());
        } else if (strcmp(spec->name, "String") == 0) {
          xt_object_set(xt_ctor_plain_protos[index], xt_symbol_well_known("iterator"),
                        xt_string_iterator_method_value());
        }
      }
      return xt_ctor_plain_protos[index];
  }
}

xt_value xt_builtin_constructor(xt_value nameValue) {
  if (!XT_IS_STRING(nameValue)) return XT_UNDEFINED;
  xt_ctor_cache_init();
  const char *name = xt_string_data(nameValue);
  int index = xt_ctor_index(name);
  if (index < 0) return XT_UNDEFINED;
  if (xt_ctor_cache[index] != XT_UNDEFINED) return xt_ctor_cache[index];

  /* The Error family already has a first-class constructor factory that keeps
   * one closure per prototype (`__ctor`), so reuse it to keep
   * `err.constructor === Error` stable no matter which side is evaluated
   * first. */
  if (xt_ctor_is_error(name)) {
    xt_value errorCtor = xt_error_constructor(nameValue);
    if (errorCtor != XT_UNDEFINED) {
      xt_ctor_cache[index] = errorCtor;
      return errorCtor;
    }
  }

  xt_value env[1] = {nameValue};
  xt_value closure = xt_closure_new((void *)xt_builtin_ctor_invoke, 1, env);
  xt_function *function = (xt_function *)XT_GET_PTR(closure);
  function->builtin_name = XT_CTOR_TABLE[index].name;
  xt_function_set_metadata(closure, nameValue, XT_CTOR_TABLE[index].arity);
  /* Cache before resolving the prototype: `Array.prototype` and
   * `Object.prototype` install their `constructor` property by asking for the
   * constructor again. */
  xt_ctor_cache[index] = closure;

  xt_value proto = xt_ctor_prototype(index, nameValue);
  if (proto != XT_UNDEFINED) {
    xt_function_set_prototype(closure, proto);
    /* `Array.prototype` and `Object.prototype` install their own constructor
     * while resolving the prototype above; every other prototype gets it here. */
    int32_t kind = XT_CTOR_TABLE[index].prototype;
    if (kind != XT_PROTO_ARRAY && kind != XT_PROTO_OBJECT) {
      xt_object_set(proto, xt_string_from_cstr("constructor"), closure);
    }
  }
  return closure;
}

/* -- statics -------------------------------------------------------------- */

static const char *const XT_ARRAY_STATICS[] = {"isArray", "of", "from"};
static const char *const XT_OBJECT_STATICS[] = {
    "keys", "values", "entries", "assign", "getOwnPropertyNames",
    "getOwnPropertySymbols", "groupBy", "freeze", "isFrozen", "fromEntries",
    "getPrototypeOf", "setPrototypeOf", "hasOwn", "is", "create",
    "defineProperty", "defineProperties", "getOwnPropertyDescriptor",
    "getOwnPropertyDescriptors",
};
static const char *const XT_NUMBER_STATICS[] = {
    "isInteger", "isSafeInteger", "isFinite", "isNaN", "parseFloat", "parseInt",
};
static const char *const XT_NUMBER_CONSTANTS[] = {
    "MAX_SAFE_INTEGER", "MIN_SAFE_INTEGER", "MAX_VALUE", "MIN_VALUE", "EPSILON",
    "POSITIVE_INFINITY", "NEGATIVE_INFINITY", "NaN",
};
static const char *const XT_STRING_STATICS[] = {"fromCharCode", "fromCodePoint", "raw"};
static const char *const XT_BIGINT_STATICS[] = {"asIntN", "asUintN"};
static const char *const XT_SYMBOL_STATICS[] = {"for", "keyFor"};
static const char *const XT_DATE_STATICS[] = {"now", "parse", "UTC"};
static const char *const XT_PROMISE_STATICS[] = {
    "resolve", "reject", "all", "allSettled", "race", "any", "withResolvers",
};
static const char *const XT_ABORT_SIGNAL_STATICS[] = {"abort", "timeout", "any"};
static const char *const XT_ARRAY_BUFFER_STATICS[] = {"isView"};
static const char *const XT_TYPED_ARRAY_STATICS[] = {"from", "of"};

static int xt_name_in(const char *name, const char *const *names, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (strcmp(name, names[i]) == 0) return 1;
  }
  return 0;
}

#define XT_NAMES_COUNT(names) (sizeof(names) / sizeof((names)[0]))

static int xt_ctor_has_static(const char *namespace, const char *method) {
  if (strcmp(namespace, "Array") == 0)
    return xt_name_in(method, XT_ARRAY_STATICS, XT_NAMES_COUNT(XT_ARRAY_STATICS));
  if (strcmp(namespace, "Object") == 0)
    return xt_name_in(method, XT_OBJECT_STATICS, XT_NAMES_COUNT(XT_OBJECT_STATICS));
  if (strcmp(namespace, "Number") == 0)
    return xt_name_in(method, XT_NUMBER_STATICS, XT_NAMES_COUNT(XT_NUMBER_STATICS));
  if (strcmp(namespace, "String") == 0)
    return xt_name_in(method, XT_STRING_STATICS, XT_NAMES_COUNT(XT_STRING_STATICS));
  if (strcmp(namespace, "BigInt") == 0)
    return xt_name_in(method, XT_BIGINT_STATICS, XT_NAMES_COUNT(XT_BIGINT_STATICS));
  if (strcmp(namespace, "Symbol") == 0)
    return xt_name_in(method, XT_SYMBOL_STATICS, XT_NAMES_COUNT(XT_SYMBOL_STATICS));
  if (strcmp(namespace, "Date") == 0)
    return xt_name_in(method, XT_DATE_STATICS, XT_NAMES_COUNT(XT_DATE_STATICS));
  if (strcmp(namespace, "Promise") == 0)
    return xt_name_in(method, XT_PROMISE_STATICS, XT_NAMES_COUNT(XT_PROMISE_STATICS));
  if (xt_ctor_is_typed_array(namespace))
    return xt_name_in(method, XT_TYPED_ARRAY_STATICS, XT_NAMES_COUNT(XT_TYPED_ARRAY_STATICS));
  if (strcmp(namespace, "AbortSignal") == 0)
    return xt_name_in(method, XT_ABORT_SIGNAL_STATICS, XT_NAMES_COUNT(XT_ABORT_SIGNAL_STATICS));
  if (strcmp(namespace, "ArrayBuffer") == 0)
    return xt_name_in(method, XT_ARRAY_BUFFER_STATICS, XT_NAMES_COUNT(XT_ARRAY_BUFFER_STATICS));
  if (xt_streams_has_static(namespace, method)) return 1;
  return 0;
}

static xt_value xt_builtin_static_call(const char *namespace, const char *method, int32_t argc,
                                       xt_value *argv) {
  xt_value nameValue = xt_string_from_cstr(namespace);
  xt_value methodValue = xt_string_from_cstr(method);
  if (strcmp(namespace, "Array") == 0) return xt_array_static(methodValue, argc, argv);
  if (strcmp(namespace, "Object") == 0) return xt_object_static(methodValue, argc, argv);
  if (strcmp(namespace, "Number") == 0) return xt_number_static(methodValue, argc, argv);
  if (strcmp(namespace, "String") == 0) return xt_string_static(methodValue, argc, argv);
  if (strcmp(namespace, "BigInt") == 0) return xt_bigint_static(methodValue, argc, argv);
  if (strcmp(namespace, "Symbol") == 0) return xt_symbol_static(methodValue, argc, argv);
  if (strcmp(namespace, "Date") == 0) return xt_date_static(methodValue, argc, argv);
  if (strcmp(namespace, "Promise") == 0) return xt_promise_static(methodValue, argc, argv);
  if (xt_ctor_is_typed_array(namespace))
    return xt_typed_array_static_by_name(nameValue, methodValue, argc, argv);
  if (strcmp(namespace, "AbortSignal") == 0) return xt_abort_signal_static(methodValue, argc, argv);
  if (strcmp(namespace, "ArrayBuffer") == 0) return xt_array_buffer_static(methodValue, argc, argv);
  if (xt_streams_has_static(namespace, method)) return xt_streams_static(methodValue, argc, argv);
  return XT_UNDEFINED;
}

static xt_value xt_builtin_static_invoke(xt_value thisValue, xt_value env, int32_t argc,
                                         xt_value *argv) {
  (void)thisValue;
  const char *namespace = xt_string_data(xt_closure_env(env, 0));
  const char *method = xt_string_data(xt_closure_env(env, 1));
  if (!namespace || !method) return XT_UNDEFINED;
  return xt_builtin_static_call(namespace, method, argc, argv);
}

xt_value xt_builtin_static_value(xt_value ctor, xt_value key) {
  if (!XT_IS_FUNCTION(ctor) || !XT_IS_STRING(key)) return XT_UNDEFINED;
  xt_function *function = (xt_function *)XT_GET_PTR(ctor);
  const char *namespace = function->builtin_name;
  if (!namespace) return XT_UNDEFINED;
  const char *method = xt_string_data(key);
  if (!method) return XT_UNDEFINED;

  /* Values that are not functions. */
  if (strcmp(namespace, "Symbol") == 0) {
    xt_value wellKnown = xt_symbol_get(key);
    if (wellKnown != XT_UNDEFINED) return wellKnown;
  }
  if (strcmp(namespace, "Number") == 0 &&
      xt_name_in(method, XT_NUMBER_CONSTANTS, XT_NAMES_COUNT(XT_NUMBER_CONSTANTS))) {
    return xt_number_static(key, 0, NULL);
  }
  if (xt_ctor_is_typed_array(namespace) && strcmp(method, "BYTES_PER_ELEMENT") == 0) {
    xt_value nameValue = xt_string_from_cstr(namespace);
    xt_value proto = xt_typed_array_prototype(nameValue);
    return xt_object_get(proto, key);
  }

  if (!xt_ctor_has_static(namespace, method)) return XT_UNDEFINED;
  if (xt_truthy(xt_object_has_own(ctor, key))) return xt_object_get(ctor, key);

  xt_value env[2] = {xt_string_from_cstr(namespace), key};
  xt_value closure = xt_closure_new((void *)xt_builtin_static_invoke, 2, env);
  xt_function_set_metadata(closure, key, 0);
  xt_object_set(ctor, key, closure);
  return closure;
}

/* -- prototype lookup for runtime kinds ----------------------------------- */

xt_value xt_builtin_prototype_for_kind(int32_t kind) {
  const char *name = NULL;
  switch (kind) {
    case XT_OBJECT_KIND_MAP: name = "Map"; break;
    case XT_OBJECT_KIND_SET: name = "Set"; break;
    case XT_OBJECT_KIND_WEAK_MAP: name = "WeakMap"; break;
    case XT_OBJECT_KIND_WEAK_SET: name = "WeakSet"; break;
    case XT_OBJECT_KIND_WEAK_REF: name = "WeakRef"; break;
    case XT_OBJECT_KIND_DATE: name = "Date"; break;
    case XT_OBJECT_KIND_REGEXP: name = "RegExp"; break;
    case XT_OBJECT_KIND_PROMISE: name = "Promise"; break;
    case XT_OBJECT_KIND_SYMBOL: name = "Symbol"; break;
    case XT_OBJECT_KIND_ARRAY_BUFFER: name = "ArrayBuffer"; break;
    default: return XT_UNDEFINED;
  }
  xt_value constructor = xt_builtin_constructor(xt_string_from_cstr(name));
  return xt_function_get_prototype(constructor);
}

/*
 * `super(...)` and the `extends` prototype link.
 *
 * A class statement chains its prototype onto the parent class's prototype and
 * runs the parent constructor from the derived one. A user class publishes its
 * constructor closure as `__ctor` on its prototype, which is what a subclass's
 * `super(...)` must run. A native/extension class (`class X extends
 * EventEmitter`) has no such hook: its constructor function is the class
 * value's own [[Prototype]] (the class statement links the two for static
 * inheritance), and its prototype object only exists once it has constructed
 * something. Both helpers hide that difference from the code generator.
 */

xt_value xt_super_construct(xt_value thisValue, xt_value owner, xt_value parentProto,
                            int32_t argc, xt_value *argv) {
  xt_value ctor = xt_get(parentProto, xt_string_from_cstr("__ctor"));
  if (XT_IS_FUNCTION(ctor)) return xt_call_with_this(ctor, thisValue, argc, argv);
  xt_value parentCtor = xt_object_get_prototype(owner);
  if (!XT_IS_FUNCTION(parentCtor)) return XT_UNDEFINED;
  /* Run the parent constructor and carry over the state it put on the instance
   * it allocated. Constructors exposed this way (EventEmitter, the streams) are
   * stateful only in lazily created properties, so this is usually a no-op. */
  xt_value parent = xt_new(parentCtor, argc, argv);
  if (!XT_IS_OBJECT(parent)) return thisValue;
  xt_value keys = xt_object_keys(parent);
  int32_t count = (int32_t)xt_to_number(xt_array_length(keys));
  for (int32_t index = 0; index < count; index++) {
    xt_value key = xt_array_get(keys, xt_number((double)index));
    xt_set(thisValue, key, xt_get(parent, key));
  }
  return thisValue;
}

xt_value xt_parent_prototype(xt_value ctor) {
  if (!XT_IS_FUNCTION(ctor)) return XT_UNDEFINED;
  /* A class value publishes its prototype object. Every other callable gets the
   * lazily created plain object a function's `.prototype` is in JavaScript —
   * never an instance: `class X extends SomeConstructor` must not run the
   * parent's body at class-definition time (it may need arguments, or have
   * side effects the program did not ask for). An extension class that wants a
   * real prototype publishes it when its constructor value is built. */
  return xt_function_prototype_object(ctor);
}

/* `new <name>(...)` where the callee is not a constructor: name the callee so
 * the error points at the source (`new missing.Thing()`), not at nothing. */
xt_value xt_new_named(xt_value ctor, xt_value name, int32_t argc, xt_value *argv) {
  if (!XT_IS_FUNCTION(ctor)) {
    xt_value label = XT_IS_STRING(name) ? name : xt_string_from_cstr("(expression)");
    xt_value message = xt_add(xt_string_from_cstr("TypeError: new "),
                              xt_add(label, xt_string_from_cstr(" is not a constructor")));
    xt_throw(xt_error_from_message(xt_string_data(message)));
    return XT_UNDEFINED;
  }
  return xt_new(ctor, argc, argv);
}
