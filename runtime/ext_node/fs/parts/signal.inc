/* -- AbortSignal listener plumbing ---------------------------------------- */

/*
 * `AbortSignal` keeps its listeners in `__listeners` as `{ fn, once }` entries
 * (see `runtime/xt_web_abort.c`). Consumers that attach a native closure store
 * the returned closure and pass it to `xt_fs_signal_forget` when the operation
 * ends, so the signal does not keep a finished stream or iterator alive.
 */

static inline int xt_fs_signal_is_aborted(xt_value signal) {
  return XT_IS_OBJECT(signal) && xt_truthy(xt_object_get_cstr(signal, "__aborted"));
}

static inline void xt_fs_signal_listen(xt_value signal, xt_value listener) {
  if (!XT_IS_OBJECT(signal) || !XT_IS_FUNCTION(listener)) return;
  if (xt_fs_signal_is_aborted(signal)) return;
  xt_value listeners = xt_object_get_cstr(signal, "__listeners");
  if (!XT_IS_ARRAY(listeners)) {
    listeners = xt_array_new(0, NULL);
    xt_object_set(signal, xt_string_from_cstr("__listeners"), listeners);
  }
  xt_value entry = xt_object_new();
  xt_object_set(entry, xt_string_from_cstr("fn"), listener);
  xt_object_set(entry, xt_string_from_cstr("once"), XT_FALSE);
  xt_array_push(listeners, entry);
}

static inline void xt_fs_signal_forget(xt_value signal, xt_value listener) {
  if (!XT_IS_OBJECT(signal) || !XT_IS_FUNCTION(listener)) return;
  xt_value listeners = xt_object_get_cstr(signal, "__listeners");
  if (!XT_IS_ARRAY(listeners)) return;
  int32_t count = (int32_t)xt_to_number(xt_array_length(listeners));
  xt_value kept = xt_array_new(0, NULL);
  for (int32_t i = 0; i < count; i++) {
    xt_value entry = xt_array_get(listeners, xt_number((double)i));
    xt_value fn = XT_IS_OBJECT(entry) ? xt_object_get_cstr(entry, "fn") : XT_UNDEFINED;
    if (fn != listener) xt_array_push(kept, entry);
  }
  xt_object_set(signal, xt_string_from_cstr("__listeners"), kept);
}
