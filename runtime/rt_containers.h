/*
 * xbintsc runtime ABI — objects, arrays and member access.
 *
 * Included by `rt.h`. The container constructors and the property/array
 * operations generated code calls, including the inline-cache entry points the
 * compiler emits for `obj.key` and `obj[key]`. Iteration (`for...of`) is the
 * last group: one uniform view over arrays, strings, Maps and Sets.
 */

#ifndef XT_RT_CONTAINERS_H
#define XT_RT_CONTAINERS_H

/* -- objects -------------------------------------------------------------- */
xt_value xt_object_new(void);
xt_value xt_object_new_with_proto(xt_value proto);

/*
 * Optional dynamic-property hooks.
 *
 * A host object that represents a *view* over external state — the GUI engine's
 * `element.style`, `element.dataset` and `getComputedStyle()` — cannot know its
 * property names when the prototype is built. Such an object installs these
 * hooks; they are consulted only when ordinary property lookup/assignment finds
 * nothing, so real properties and accessors keep precedence.
 *
 * `get` returns `XT_UNDEFINED` when it does not handle the key. `set`, `has`
 * and `remove` return non-zero when they handled the operation; `keys` returns
 * an array of the dynamically visible string keys (or `XT_UNDEFINED`).
 * `data` is the host pointer handed to `xt_object_set_hooks`. Hooks must not
 * store `xt_value`s outside a runtime object the collector can reach.
 */
typedef struct xt_object_hooks {
  xt_value (*get)(xt_value self, xt_value key, void *data);
  int (*set)(xt_value self, xt_value key, xt_value value, void *data);
  int (*has)(xt_value self, xt_value key, void *data);
  int (*remove)(xt_value self, xt_value key, void *data);
  xt_value (*keys)(xt_value self, void *data);
} xt_object_hooks;

/** Install (or clear, with NULL) the dynamic-property hooks of `obj`. */
xt_value xt_object_set_hooks(xt_value obj, const xt_object_hooks *hooks, void *data);
/** The shared `Object.prototype` object (root of the ordinary object chain). */
xt_value xt_object_prototype(void);
/** The shared `Function.prototype` object. */
xt_value xt_function_prototype(void);
/** A function value's own `.prototype` object, created (with `constructor`) on
 *  first use so `Foo.prototype.bar = ...` and `new Foo()` agree. */
xt_value xt_function_prototype_object(xt_value value);
/**
 * Install the built-in methods of `kind` (a constructor name such as "Map") on
 * `proto` as unbound first-class closures, so `Map.prototype.get.bind(m)` works.
 */
void xt_install_proto_methods(xt_value proto, const char *kind);
/** `Function.prototype[Symbol.hasInstance]` (cached). */
xt_value xt_function_has_instance_method(void);
xt_value xt_object_get(xt_value obj, xt_value key);
xt_value xt_object_get_prototype(xt_value obj);
xt_value xt_object_set_prototype(xt_value obj, xt_value proto);
/** Define `get name()` / `set name(v)` accessors on an object. */
xt_value xt_object_define_getter(xt_value obj, xt_value key, xt_value getter);
xt_value xt_object_define_setter(xt_value obj, xt_value key, xt_value setter);
xt_value xt_object_freeze(xt_value obj);
int xt_object_is_frozen(xt_value obj);
xt_value xt_object_from_entries(xt_value entries);
xt_value xt_object_has_own(xt_value obj, xt_value key);
xt_value xt_object_get_cstr(xt_value obj, const char *key);
xt_value xt_object_set(xt_value obj, xt_value key, xt_value value);
xt_value xt_object_has(xt_value obj, xt_value key);
xt_value xt_object_keys(xt_value obj);
xt_value xt_object_values(xt_value obj);
xt_value xt_object_entries(xt_value obj);
xt_value xt_object_assign(int32_t argc, xt_value *argv);
xt_value xt_object_spread(xt_value target, xt_value source);
/** Own enumerable properties of `source` except the keys in `argv` (object rest). */
xt_value xt_object_rest(xt_value source, int32_t argc, xt_value *argv);

/* -- arrays --------------------------------------------------------------- */
xt_value xt_array_new(int32_t count, xt_value *items);
/** The shared `Array.prototype` array. */
xt_value xt_array_prototype(void);
xt_value xt_array_get(xt_value arr, xt_value index);
xt_value xt_array_set(xt_value arr, xt_value index, xt_value value);
xt_value xt_array_push(xt_value arr, xt_value value);
xt_value xt_array_length(xt_value arr);
xt_value xt_array_spread(xt_value target, xt_value source);
int32_t xt_array_size(xt_value value);
xt_value *xt_array_items(xt_value value);

/* `for...of` iteration: dispatch over arrays, strings, Maps and Sets. */
xt_value xt_iter_length(xt_value value);
xt_value xt_iter_value(xt_value value, xt_value index);

/* -- generic member access ------------------------------------------------ */
xt_value xt_get(xt_value target, xt_value key);
/** Interned shape/offset inline cache for a property read. `cache` points at
 * two zero-initialised i64 words owned by the generated code. */
xt_value xt_get_ic(xt_value target, xt_value key, int64_t *cache);
xt_value xt_set(xt_value target, xt_value key, xt_value value);
/** `obj[key]` read with an element fast path: typed arrays and plain arrays are
 * answered without the general dispatch, everything else goes to `xt_get_ic`. */
xt_value xt_get_element(xt_value target, xt_value key, int64_t *cache);
/** `obj[key] = value` with the same element fast path. */
xt_value xt_set_element(xt_value target, xt_value key, xt_value value);
/* Materialise a first-class runtime method value (`arr.map`) as an unbound
 * closure that expects the receiver through `this`. Returns `XT_UNDEFINED` when
 * `name` is not a method of `target`, so it can be used as a property fallback. */
xt_value xt_method_value(xt_value target, xt_value name);

#endif /* XT_RT_CONTAINERS_H */
