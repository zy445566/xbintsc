/*
 * xbintsc runtime - built-in iterator objects.
 *
 * Included by access.inc in place: xt_get needs xt_array_iterator_method
 * for arr[Symbol.iterator]. Keeping it separate holds each file under the
 * repository's 600-line cap.
 */


/* -- Array iterator objects ------------------------------------------------ */
/*
 * `for...of` and spread use the internal index protocol, but libraries also
 * call the iterator methods explicitly (`arr[Symbol.iterator]()`, `keys()`,
 * `values()`, `entries()`, `Array.from`, manual `.next()`). Each call builds a
 * small iterator object: `next` closes over the array and a one-element box
 * holding the current index, and the iterator is itself iterable, so it can be
 * passed back to `for...of` / spread.
 *
 * `kind` selects what each step yields: 0 the element (`values` and
 * `[Symbol.iterator]`), 1 the index (`keys`) or 2 an `[index, element]` pair
 * (`entries`). The array is read live, so an iterator sees elements pushed or
 * removed between two `next()` calls.
 */
static xt_value xt_array_iterator_next(xt_value thisValue, xt_value env, int32_t argc,
                                       xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value array = xt_closure_env(env, 0);
  xt_value indexBox = xt_closure_env(env, 1);
  int32_t kind = xt_to_int32(xt_closure_env(env, 2));
  int32_t index = xt_to_int32(xt_get(indexBox, xt_number(0)));
  xt_array *items = xt_as_array(array);
  xt_value result = xt_object_new();
  if (!items || index < 0 || (uint32_t)index >= items->length) {
    xt_object_set(result, xt_string_from_cstr("value"), XT_UNDEFINED);
    xt_object_set(result, xt_string_from_cstr("done"), XT_TRUE);
    return result;
  }
  xt_value value = items->items[index];
  if (kind == 1) {
    value = xt_number((double)index);
  } else if (kind == 2) {
    xt_value pair[2] = {xt_number((double)index), value};
    value = xt_array_new(2, pair);
  }
  xt_object_set(result, xt_string_from_cstr("value"), value);
  xt_object_set(result, xt_string_from_cstr("done"), XT_FALSE);
  xt_set(indexBox, xt_number(0), xt_number(index + 1));
  return result;
}

static xt_value xt_iterator_return_this(xt_value thisValue, xt_value env, int32_t argc,
                                        xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  return thisValue;
}

/*
 * Build a built-in iterator object: `next` is the closure over `captured`, and
 * `[Symbol.iterator]` returns the iterator itself, which the iteration protocol
 * requires so that `[...it]`, `Array.from(it)` and `for...of` consume it.
 */
xt_value xt_iterator_build(void *nextFn, xt_value *captured, int32_t count) {
  xt_value iterator = xt_object_new();
  xt_object_set(iterator, xt_string_from_cstr("next"), xt_closure_new(nextFn, count, captured));
  xt_object_set(iterator, xt_symbol_well_known("iterator"),
                xt_closure_new((void *)xt_iterator_return_this, 0, NULL));
  return iterator;
}

/* -- String iterator objects ---------------------------------------------- */
/*
 * `"ab"[Symbol.iterator]()` yields one code point per `next()`, exactly the
 * sequence `for...of` and spread use. The internal loop protocol can read a
 * string directly, but the well-known symbol must also be a callable method:
 * generic helpers look it up before deciding how to iterate.
 */
static xt_value xt_string_iterator_next(xt_value thisValue, xt_value env, int32_t argc,
                                        xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value text = xt_closure_env(env, 0);
  xt_value indexBox = xt_closure_env(env, 1);
  int32_t index = xt_to_int32(xt_get(indexBox, xt_number(0)));
  xt_string *string = xt_as_string(text);
  int32_t count = string ? (int32_t)xt_string_code_point_count(string) : 0;
  xt_value result = xt_object_new();
  if (!string || index < 0 || index >= count) {
    xt_object_set(result, xt_string_from_cstr("value"), XT_UNDEFINED);
    xt_object_set(result, xt_string_from_cstr("done"), XT_TRUE);
    return result;
  }
  xt_object_set(result, xt_string_from_cstr("value"), xt_string_code_point_value(string, index));
  xt_object_set(result, xt_string_from_cstr("done"), XT_FALSE);
  xt_set(indexBox, xt_number(0), xt_number(index + 1));
  return result;
}

static xt_value xt_string_iterator_method_invoke(xt_value thisValue, xt_value env, int32_t argc,
                                                 xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (!XT_IS_STRING(thisValue)) {
    xt_value message = xt_string_from_cstr("String.prototype[Symbol.iterator] called on a non-string");
    xt_throw(xt_type_error_ctor(1, &message));
  }
  xt_value indexBox = xt_array_new(0, NULL);
  xt_array_push(indexBox, xt_number(0));
  xt_value captured[2] = {thisValue, indexBox};
  return xt_iterator_build((void *)xt_string_iterator_next, captured, 2);
}

/* Stable method value, rooted for the collector. */
static xt_value xt_string_iterator_method_cached = XT_UNDEFINED;

xt_value xt_string_iterator_method_value(void) {
  if (!XT_IS_FUNCTION(xt_string_iterator_method_cached)) {
    xt_string_iterator_method_cached = xt_closure_new((void *)xt_string_iterator_method_invoke, 0, NULL);
    xt_gc_add_root(&xt_string_iterator_method_cached);
  }
  return xt_string_iterator_method_cached;
}

int xt_value_is_iterable(xt_value value) {
  if (XT_IS_ARRAY(value) || XT_IS_STRING(value) || xt_is_map(value) || xt_is_set(value) ||
      xt_is_generator(value) || xt_typed_array_kind_of(value) >= 0)
    return 1;
  if (!XT_IS_OBJECT(value)) return 0;
  return XT_IS_FUNCTION(xt_object_get(value, xt_symbol_well_known("iterator")));
}

/* Array destructuring lowers to the iteration protocol (see the codegen), so a
 * binding target can be any iterable. The iterator is opened once and each
 * pattern position consumes the next element; an elision calls `step` and
 * discards the value, which is what advances a generator or custom iterator.
 * Array / string / Map / Set / typed-array protocols are index based, so the
 * same call works for both. */
xt_value xt_destructure_step(xt_value iterator, xt_value index) {
  if (!xt_truthy(xt_iter_has(iterator, index))) return XT_UNDEFINED;
  return xt_iter_value(iterator, index);
}

/* `[...rest]` in a binding / assignment pattern: collect every remaining
 * element into a new array instead of calling `slice`, which only arrays and
 * strings implement. */
xt_value xt_destructure_rest(xt_value iterator, xt_value startIndex) {
  xt_value array = xt_array_new(0, NULL);
  int32_t index = xt_to_int32(startIndex);
  for (;;) {
    xt_value key = xt_number((double)index);
    if (!xt_truthy(xt_iter_has(iterator, key))) break;
    xt_array_push(array, xt_iter_value(iterator, key));
    index++;
  }
  return array;
}

/* Iterator over an array: `kind` 0 yields elements, 1 indices and 2
 * `[index, element]` pairs. `keys` / `values` / `entries` and every built-in
 * whose iterator is a snapshot (Map, Set, typed arrays, Buffer, Headers) use
 * it; JavaScript returns an iterator object there, not an array, and callers
 * call `.next()` on it. */
xt_value xt_array_iterator_kind(xt_value array, int32_t kind) {
  xt_value indexBox = xt_array_new(0, NULL);
  xt_array_push(indexBox, xt_number(0));
  xt_value captured[3] = {array, indexBox, xt_number((double)kind)};
  return xt_iterator_build((void *)xt_array_iterator_next, captured, 3);
}

static xt_value xt_array_iterator(xt_value thisValue, xt_value env, int32_t argc,
                                  xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (!XT_IS_ARRAY(thisValue)) {
    xt_value message =
        xt_string_from_cstr("Array.prototype[Symbol.iterator] called on a non-array");
    xt_throw(xt_type_error_ctor(1, &message));
  }
  return xt_array_iterator_kind(thisValue, 0);
}

/* The method value is stable (`arr[Symbol.iterator] === arr[Symbol.iterator]`),
 * so cache it and root the cache for the collector. */
static xt_value xt_array_iterator_method_value = XT_UNDEFINED;

static xt_value xt_array_iterator_method(void) {
  if (!XT_IS_FUNCTION(xt_array_iterator_method_value)) {
    xt_array_iterator_method_value = xt_closure_new((void *)xt_array_iterator, 0, NULL);
    xt_gc_add_root(&xt_array_iterator_method_value);
  }
  return xt_array_iterator_method_value;
}

