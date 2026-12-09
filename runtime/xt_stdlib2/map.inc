/* -- Map ------------------------------------------------------------------ */

int xt_is_map(xt_value value) {
  return XT_IS_OBJECT(value) && ((xt_object *)XT_GET_PTR(value))->header.kind == XT_OBJECT_KIND_MAP;
}

int32_t xt_map_size(xt_value value) {
  if (!xt_is_map(value)) return 0;
  return (int32_t)((xt_map *)XT_GET_PTR(value))->count;
}

static int32_t xt_map_index(xt_map *map, xt_value key) {
  for (uint32_t i = 0; i < map->count; i++) if (xt_value_equals(map->keys[i], key)) return (int32_t)i;
  return -1;
}

static void xt_map_set(xt_map *map, xt_value key, xt_value value) {
  int32_t index = xt_map_index(map, key);
  if (index >= 0) { map->values[index] = value; return; }
  if (map->count >= map->capacity) {
    uint32_t capacity = map->capacity == 0 ? 8 : map->capacity * 2;
    map->keys = (xt_value *)realloc(map->keys, sizeof(xt_value) * capacity);
    map->values = (xt_value *)realloc(map->values, sizeof(xt_value) * capacity);
    if (!map->keys || !map->values) abort();
    map->capacity = capacity;
  }
  map->keys[map->count] = key;
  map->values[map->count] = value;
  map->count++;
}

static int xt_map_delete(xt_map *map, xt_value key) {
  int32_t index = xt_map_index(map, key);
  if (index < 0) return 0;
  for (uint32_t i = (uint32_t)index + 1; i < map->count; i++) {
    map->keys[i - 1] = map->keys[i];
    map->values[i - 1] = map->values[i];
  }
  map->count--;
  return 1;
}

/* Add every entry an arbitrary iterable yields: arrays, Maps, Sets, generators
 * and objects with `[Symbol.iterator]` all go through the iteration protocol,
 * so `new Map(otherMap)` and `new Map(map.entries())` work like JavaScript
 * rather than silently producing an empty map. */
static void xt_map_add_iterable(xt_map *map, xt_value iterable) {
  xt_value iterator = xt_iter_open(iterable);
  int32_t index = 0;
  while (xt_truthy(xt_iter_has(iterator, xt_number((double)index)))) {
    xt_array *pair = xt_as_array(xt_iter_value(iterator, xt_number((double)index)));
    if (pair && pair->length >= 2) xt_map_set(map, pair->items[0], pair->items[1]);
    index++;
  }
}

xt_value xt_map_ctor(int32_t argc, xt_value *argv) {
  xt_map *map = (xt_map *)xt_alloc(sizeof(xt_map), XT_OBJECT_KIND_MAP);
  map->keys = NULL; map->values = NULL; map->count = 0; map->capacity = 0;
  xt_value iterable = xt_arg_at(argc, argv, 0);
  if (XT_IS_ARRAY(iterable)) {
    xt_array *array = xt_as_array(iterable);
    for (uint32_t i = 0; i < array->length; i++) {
      xt_array *pair = xt_as_array(array->items[i]);
      if (pair && pair->length >= 2) xt_map_set(map, pair->items[0], pair->items[1]);
    }
  } else if (!XT_IS_UNDEFINED(iterable) && !XT_IS_NULL(iterable)) {
    xt_map_add_iterable(map, iterable);
  }
  return XT_FROM_PTR(XT_TAG_OBJECT, map);
}

/*
 * `map.keys()` / `values()` / `entries()` return live iterators: `next()` reads
 * the map's current contents, so an entry added after the iterator was created
 * is still visited, exactly as JavaScript specifies (and as `for...of` over the
 * map already behaves). The state travels in the closure environment: the map,
 * a one-element box holding the cursor and the kind (0 keys, 1 values,
 * 2 `[key, value]` pairs).
 */
static xt_value xt_map_iterator_next(xt_value thisValue, xt_value env, int32_t argc,
                                     xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value target = xt_closure_env(env, 0);
  xt_value indexBox = xt_closure_env(env, 1);
  int32_t kind = xt_to_int32(xt_closure_env(env, 2));
  int32_t index = xt_to_int32(xt_get(indexBox, xt_number(0)));
  xt_map *map = (xt_map *)XT_GET_PTR(target);
  xt_value result = xt_object_new();
  if (index < 0 || (uint32_t)index >= map->count) {
    xt_object_set(result, xt_string_from_cstr("value"), XT_UNDEFINED);
    xt_object_set(result, xt_string_from_cstr("done"), XT_TRUE);
    return result;
  }
  xt_value value = map->keys[index];
  if (kind == 1) {
    value = map->values[index];
  } else if (kind == 2) {
    xt_value pair[2] = {map->keys[index], map->values[index]};
    value = xt_array_new(2, pair);
  }
  xt_object_set(result, xt_string_from_cstr("value"), value);
  xt_object_set(result, xt_string_from_cstr("done"), XT_FALSE);
  xt_set(indexBox, xt_number(0), xt_number(index + 1));
  return result;
}

static xt_value xt_map_iterator(xt_value target, int32_t kind) {
  xt_value indexBox = xt_array_new(0, NULL);
  xt_array_push(indexBox, xt_number(0));
  xt_value captured[3] = {target, indexBox, xt_number((double)kind)};
  return xt_iterator_build((void *)xt_map_iterator_next, captured, 3);
}

static xt_value xt_map_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled) {
  *handled = 1;
  xt_map *map = (xt_map *)XT_GET_PTR(target);
  if (strcmp(method, "set") == 0) { xt_map_set(map, xt_arg_at(argc, argv, 0), xt_arg_at(argc, argv, 1)); return target; }
  if (strcmp(method, "get") == 0) {
    int32_t index = xt_map_index(map, xt_arg_at(argc, argv, 0));
    return index >= 0 ? map->values[index] : XT_UNDEFINED;
  }
  if (strcmp(method, "has") == 0) return xt_bool(xt_map_index(map, xt_arg_at(argc, argv, 0)) >= 0);
  if (strcmp(method, "delete") == 0) return xt_bool(xt_map_delete(map, xt_arg_at(argc, argv, 0)));
  if (strcmp(method, "clear") == 0) { map->count = 0; return XT_UNDEFINED; }
  if (strcmp(method, "forEach") == 0) {
    xt_value fn = xt_arg_at(argc, argv, 0);
    for (uint32_t i = 0; i < map->count; i++) { xt_value args[3] = {map->values[i], map->keys[i], target}; xt_closure_call(fn, 3, args); }
    return XT_UNDEFINED;
  }
  if (strcmp(method, "keys") == 0) return xt_map_iterator(target, 0);
  if (strcmp(method, "values") == 0) return xt_map_iterator(target, 1);
  if (strcmp(method, "entries") == 0) return xt_map_iterator(target, 2);
  *handled = 0;
  return XT_UNDEFINED;
}
