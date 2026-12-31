/*
 * Return an owned array of physical property positions in JavaScript's
 * canonical own-key order: array-index strings ascending, then other strings in
 * insertion order, then symbols in insertion order. The caller frees the array.
 */
typedef struct {
  uint32_t position;
  uint32_t index;
} xt_index_order_entry;

static int xt_index_order_compare(const void *left, const void *right) {
  const xt_index_order_entry *a = (const xt_index_order_entry *)left;
  const xt_index_order_entry *b = (const xt_index_order_entry *)right;
  return a->index < b->index ? -1 : (a->index > b->index ? 1 : 0);
}

uint32_t *xt_object_key_order(xt_object *obj, uint32_t *out_count) {
  uint32_t count = obj ? obj->count : 0;
  *out_count = count;
  if (count == 0) return NULL;
  uint32_t index_count = 0;
  uint32_t string_count = 0;
  for (uint32_t i = 0; i < count; i++) {
    xt_value key = obj->properties[i].key;
    uint32_t index = 0;
    if (XT_IS_STRING(key) && xt_key_is_array_index(xt_as_string(key), &index)) index_count++;
    else if (XT_IS_STRING(key)) string_count++;
  }
  xt_index_order_entry *entries =
      index_count > 0 ? (xt_index_order_entry *)malloc(sizeof(xt_index_order_entry) * index_count) : NULL;
  uint32_t *positions = (uint32_t *)malloc(sizeof(uint32_t) * count);
  if (!positions || (index_count > 0 && !entries)) {
    fprintf(stderr, "xbintsc: out of memory ordering object keys\n");
    abort();
  }
  uint32_t index_at = 0;
  uint32_t string_at = 0;
  uint32_t symbol_at = index_count + string_count;
  for (uint32_t i = 0; i < count; i++) {
    xt_value key = obj->properties[i].key;
    uint32_t index = 0;
    if (XT_IS_STRING(key) && xt_key_is_array_index(xt_as_string(key), &index)) {
      entries[index_at].position = i;
      entries[index_at].index = index;
      index_at++;
    } else if (XT_IS_STRING(key)) {
      positions[index_count + string_at] = i;
      string_at++;
    } else {
      positions[symbol_at] = i;
      symbol_at++;
    }
  }
  if (index_count > 0) qsort(entries, index_count, sizeof(xt_index_order_entry), xt_index_order_compare);
  for (uint32_t i = 0; i < index_count; i++) positions[i] = entries[i].position;
  free(entries);
  return positions;
}

xt_value xt_object_keys(xt_value value) {
  xt_value result = xt_array_new(0, NULL);
  /* A typed array's enumerable own keys are its indices; `length` and the
   * buffer metadata are observable but not enumerable. */
  int typed = xt_typed_array_kind_of(value);
  if (typed >= 0) {
    uint32_t length = (uint32_t)xt_to_number(xt_object_get_cstr(value, "length"));
    for (uint32_t i = 0; i < length; i++) {
      char buffer[32];
      snprintf(buffer, sizeof(buffer), "%u", i);
      xt_array_push(result, xt_string_from_cstr(buffer));
    }
    return result;
  }
  if (XT_IS_OBJECT(value)) {
    xt_object *obj = (xt_object *)XT_GET_PTR(value);
    /* Map/Set/Date/RegExp/Promise/Symbol use their own layout and have no
     * property bag; reading `obj->count` there walked off the end of the
     * allocation (`Object.getOwnPropertyNames(new Map())` crashed). */
    if (!xt_kind_is_object(obj->header.kind)) {
      return result;
    }
    uint32_t order_count = 0;
    uint32_t *order = xt_object_key_order(obj, &order_count);
    for (uint32_t i = 0; i < order_count; i++) {
      xt_value key = obj->properties[order[i]].key;
      if (XT_IS_STRING(key)) xt_array_push(result, key);
    }
    free(order);
    /* Dynamic keys of a host view (`element.dataset`, ...), appended without
     * repeating a real property that was just pushed. */
    xt_object_append_dynamic_keys(obj, value, result);
    return result;
  }
  if (XT_IS_ARRAY(value)) {
    xt_array *array = (xt_array *)XT_GET_PTR(value);
    for (uint32_t i = 0; i < array->length; i++) {
      char buffer[32];
      snprintf(buffer, sizeof(buffer), "%u", i);
      xt_array_push(result, xt_string_from_cstr(buffer));
    }
    if (XT_IS_OBJECT(array->extra)) {
      xt_object *extra = (xt_object *)XT_GET_PTR(array->extra);
      uint32_t order_count = 0;
      uint32_t *order = xt_object_key_order(extra, &order_count);
      for (uint32_t i = 0; i < order_count; i++) {
        xt_value key = extra->properties[order[i]].key;
        if (XT_IS_STRING(key)) xt_array_push(result, key);
      }
      free(order);
    }
    return result;
  }
  if (XT_IS_STRING(value)) {
    xt_string *s = xt_as_string(value);
    uint32_t units = xt_string_utf16_length(s);
    for (uint32_t i = 0; i < units; i++) {
      char buffer[32];
      snprintf(buffer, sizeof(buffer), "%u", i);
      xt_array_push(result, xt_string_from_cstr(buffer));
    }
    return result;
  }
  return result;
}
