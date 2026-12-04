/*
 * xbintsc runtime ABI — standard library dispatch.
 *
 * Included by `rt.h`. The first-class built-in constructors, their statics and
 * prototypes, `Math` / `JSON` dispatch, the error family and the Map / Set /
 * Date / RegExp constructors — plus the global functions (`parseInt`, the URI
 * codecs, the `Number` / `String` / `Boolean` constructors) that are not part
 * of any namespace object.
 */

#ifndef XT_RT_STDLIB_H
#define XT_RT_STDLIB_H

/* -- standard library dispatch -------------------------------------------- */
/* -- built-in constructors as first-class values -------------------------- */
/** The first-class value of a built-in constructor (`Array`, `Map`, ...). */
xt_value xt_builtin_constructor(xt_value name);
/** A static method/value of a first-class constructor (`A.isArray`, ...). */
xt_value xt_builtin_static_value(xt_value ctor, xt_value key);
/** The constructor prototype for a runtime object kind (`Map` -> Map.prototype). */
xt_value xt_builtin_prototype_for_kind(int32_t kind);
/** `Array(...)` / `new Array(...)`. */
xt_value xt_array_ctor(int32_t argc, xt_value *argv);
/** `Object(...)` / `new Object(...)`. */
xt_value xt_object_ctor(int32_t argc, xt_value *argv);
/** Call `target[name](...)`, falling back to built-in Array/String methods. */
xt_value xt_call_method(xt_value target, xt_value name, int32_t argc, xt_value *argv);
/** `obj.name(...)` with a monomorphic method inline cache: `cache` points at
 * three zero-initialised i64 words owned by the generated code. A hit calls the
 * cached slot's current value with `target` as `this`; a miss runs the full
 * dispatch and then fills the cache. */
xt_value xt_call_method_ic(xt_value target, xt_value name, int32_t argc, xt_value *argv,
                           int64_t *cache);
/** Implements `Math.<name>(...)`; the name is interned by the compiler. */
xt_value xt_math_call(xt_value name, int32_t argc, xt_value *argv);
/* The first-class `Math` object (function members as native closures). */
xt_value xt_math_object(int32_t argc, xt_value *argv);
/** Implements `JSON.parse` / `JSON.stringify`. */
xt_value xt_json_parse(int32_t argc, xt_value *argv);
xt_value xt_json_stringify(int32_t argc, xt_value *argv);
/** Implements `Array.<name>(...)` statics and the `Array(...)` constructor. */
xt_value xt_array_static(xt_value name, int32_t argc, xt_value *argv);
/** Implements `Object.<name>(...)` statics. */
xt_value xt_object_static(xt_value name, int32_t argc, xt_value *argv);
/** Implements `Number.<name>(...)` / `String.<name>(...)` statics. */
xt_value xt_number_static(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_string_static(xt_value name, int32_t argc, xt_value *argv);
/** Error-family construction and prototype lookup by constructor name. */
xt_value xt_error_ctor_by_name(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_error_prototype(xt_value name);
xt_value xt_error_constructor(xt_value name);
/* Construct a `TypeError` / `RangeError` with one message argument; used by
 * `fetch`, the standard library and extensions. */
xt_value xt_type_error_ctor(int32_t argc, xt_value *argv);
xt_value xt_range_error_ctor(int32_t argc, xt_value *argv);
/** Map / Set constructors and dispatch. */
xt_value xt_map_ctor(int32_t argc, xt_value *argv);
xt_value xt_set_ctor(int32_t argc, xt_value *argv);
xt_value xt_date_ctor(int32_t argc, xt_value *argv);
xt_value xt_date_static(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_regexp_ctor(int32_t argc, xt_value *argv);

/* -- global functions ------------------------------------------------------ */
xt_value xt_parse_int(int32_t argc, xt_value *argv);
xt_value xt_parse_float(int32_t argc, xt_value *argv);
xt_value xt_is_nan(int32_t argc, xt_value *argv);
xt_value xt_is_finite(int32_t argc, xt_value *argv);
xt_value xt_encode_uri_component(int32_t argc, xt_value *argv);
xt_value xt_encode_uri(int32_t argc, xt_value *argv);
xt_value xt_decode_uri_component(int32_t argc, xt_value *argv);
xt_value xt_decode_uri(int32_t argc, xt_value *argv);
xt_value xt_number_ctor(int32_t argc, xt_value *argv);
xt_value xt_string_ctor(int32_t argc, xt_value *argv);
xt_value xt_boolean_ctor(int32_t argc, xt_value *argv);
/* Deep clone arrays/objects/Map/Set/Date/RegExp/typed arrays. */
xt_value xt_structured_clone(int32_t argc, xt_value *argv);
/** `key in obj` (the key is the left operand). */
xt_value xt_in(xt_value key, xt_value obj);
/** `delete obj[key]`; removes object properties, clears array elements. */
xt_value xt_delete(xt_value obj, xt_value key);
/** Collect `argv[start..argc)` into a new array (rest parameters). */
xt_value xt_rest_args(int32_t argc, xt_value *argv, int32_t start);

#endif /* XT_RT_STDLIB_H */
