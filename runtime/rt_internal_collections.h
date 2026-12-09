/*
 * xbintsc runtime — collections: Map, Set, Weak collections, Date and RegExp.
 *
 * Included by `rt_internal.h` after the object model. The heap layouts of the
 * collection kinds, their predicates and the operations the standard library
 * and the iteration protocol call. `Promise` lives with the coroutine runtime
 * (see `rt_internal_execution.h`).
 */

#ifndef XT_RT_INTERNAL_COLLECTIONS_H
#define XT_RT_INTERNAL_COLLECTIONS_H

/* -- collection / date / regexp representations --------------------------- */
typedef struct {
  xt_header header;
  xt_value *keys;
  xt_value *values;
  uint32_t count;
  uint32_t capacity;
} xt_map;

typedef struct {
  xt_header header;
  xt_value *values;
  uint32_t count;
  uint32_t capacity;
} xt_set_object;

/* Weak collections. Keys (WeakMap/WeakSet) and the target of a WeakRef are
 * deliberately not traced by the collector: `xt_weak_gc_*` in xt_weak.c
 * implements the ephemeron fixed point and clears unreachable refs. */
typedef struct {
  xt_header header;
  xt_value *keys;
  xt_value *values;
  uint32_t count;
  uint32_t capacity;
} xt_weak_map;

typedef struct {
  xt_header header;
  xt_value *values;
  uint32_t count;
  uint32_t capacity;
} xt_weak_set;

typedef struct {
  xt_header header;
  xt_value target;
} xt_weak_ref;

typedef struct {
  xt_header header;
  double time;
} xt_date;

typedef struct {
  xt_header header;
  xt_value source;
  xt_value flags;
  double last_index;
} xt_regexp;

/* Map / Set / Date / RegExp operations (xt_stdlib.c and friends). */
int xt_is_map(xt_value value);
int xt_is_set(xt_value value);
int xt_is_date(xt_value value);
int xt_is_regexp(xt_value value);
int32_t xt_map_size(xt_value value);
int32_t xt_set_size(xt_value value);
int xt_regexp_find(xt_value regexp, xt_value input, int32_t start, int32_t *matchStart, int32_t *matchEnd);
xt_value xt_regexp_exec(xt_value regexp, xt_value input);
xt_value xt_regexp_match(xt_value input, xt_value regexp);
xt_value xt_regexp_match_all(xt_value input, xt_value regexp);
xt_value xt_regexp_replace(xt_value value, xt_value regexp, xt_value replacement);
xt_value xt_regexp_split(xt_value value, xt_value regexp, xt_value limit);
xt_value xt_regexp_get_property(xt_value regexp, xt_value key);

/* WeakMap / WeakSet / WeakRef (xt_weak.c). */
int xt_is_weak_map(xt_value value);
int xt_is_weak_set(xt_value value);
int xt_is_weak_ref(xt_value value);
xt_value xt_weak_map_ctor(int32_t argc, xt_value *argv);
xt_value xt_weak_set_ctor(int32_t argc, xt_value *argv);
xt_value xt_weak_ref_ctor(int32_t argc, xt_value *argv);
xt_value xt_weak_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);

/* `for...of` internals (`xt_iter_length` / `xt_iter_value` are public; see
 * `rt_containers.h`). Per-step iteration check: generators pull the next value
 * here; the index is ignored because the value is cached until `xt_iter_value`
 * reads it. */
xt_value xt_iter_has(xt_value value, xt_value index);
/* Resolve the iteration protocol once: returns `value` for the built-in index
 * protocols, or a wrapper around `value[Symbol.iterator]()` otherwise. */
xt_value xt_iter_open(xt_value value);

/* Built-in iterator objects. `keys` / `values` / `entries` return an iterator
 * object with `next()` (itself iterable), never an array: libraries call
 * `map.keys().next()`, which an array does not support. `nextFn` is the
 * closure body, `captured` its environment. */
xt_value xt_iterator_build(void *nextFn, xt_value *captured, int32_t count);
/* Iterator over an array: `kind` 0 yields elements, 1 indices, 2 `[index,
 * element]` pairs. */
xt_value xt_array_iterator_kind(xt_value array, int32_t kind);

#endif /* XT_RT_INTERNAL_COLLECTIONS_H */
