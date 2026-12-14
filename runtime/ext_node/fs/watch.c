/*
 * `fs.watch` / `fs.promises.watch` for xbintsc.
 *
 * Both use the polling backend in watch_backend.c: each watcher has a thread
 * that snapshots the path every 100ms and reports `rename` (created/removed)
 * and `change` (mtime/size) events on the reactor. `fs.watch` returns an
 * `FSWatcher`-shaped emitter; `fs.promises.watch` returns an async iterator of
 * `{ eventType, filename }` records, like Node.
 *
 * `fs.watchFile` / `fs.unwatchFile` remain inert for now: Node's version
 * reports full `Stat` snapshots and is a separate API from `fs.watch`.
 */

#include "../node_common.h"
#include "async_job.h"
#include "watch_backend.h"

#define XT_FS_WATCH_POLL_MS 100

typedef struct xt_fs_watch_wrapper {
  struct xt_fs_watch_wrapper *next;
  xt_value object;
  xt_fs_watch_backend *backend;
  xt_value pending;
  xt_value queue;
  xt_value signal;
  xt_value signal_listener;
  xt_value error;
  int iterator;
  int closed;
  int error_reported;
} xt_fs_watch_wrapper;

static xt_fs_watch_wrapper *g_watch_wrappers = NULL;
static int g_watch_gc_registered = 0;

static void xt_fs_watch_scan_roots(void) {
  for (xt_fs_watch_wrapper *wrapper = g_watch_wrappers; wrapper != NULL; wrapper = wrapper->next) {
    xt_gc_mark_value(wrapper->object);
    xt_gc_mark_value(wrapper->pending);
    xt_gc_mark_value(wrapper->queue);
    xt_gc_mark_value(wrapper->signal);
    xt_gc_mark_value(wrapper->signal_listener);
    xt_gc_mark_value(wrapper->error);
  }
}

static void xt_fs_watch_register_gc(void) {
  if (g_watch_gc_registered) return;
  g_watch_gc_registered = 1;
  xt_gc_register_root_provider(xt_fs_watch_scan_roots);
}

static void xt_fs_watch_link(xt_fs_watch_wrapper *wrapper) {
  xt_fs_watch_register_gc();
  wrapper->next = g_watch_wrappers;
  g_watch_wrappers = wrapper;
}

static void xt_fs_watch_unlink(xt_fs_watch_wrapper *wrapper) {
  if (g_watch_wrappers == wrapper) {
    g_watch_wrappers = wrapper->next;
  } else {
    for (xt_fs_watch_wrapper *cursor = g_watch_wrappers; cursor != NULL; cursor = cursor->next) {
      if (cursor->next == wrapper) {
        cursor->next = wrapper->next;
        break;
      }
    }
  }
  wrapper->next = NULL;
}

static xt_fs_watch_wrapper *xt_fs_watch_wrapper_of(xt_value value) {
  double pointer = xt_to_number(xt_object_get_cstr(value, "__xt_watch"));
  if (!(pointer > 0)) return NULL;
  return (xt_fs_watch_wrapper *)(uintptr_t)pointer;
}

static xt_value xt_fs_watch_step(xt_value value, int done) {
  xt_value result = xt_object_new();
  xt_node_set(result, "value", done ? XT_UNDEFINED : value);
  xt_node_set(result, "done", done ? XT_TRUE : XT_FALSE);
  return result;
}

static xt_value xt_fs_watch_record(const char *event_type, const char *filename) {
  xt_value record = xt_object_new();
  xt_node_set(record, "eventType", xt_string_from_cstr(event_type));
  xt_node_set(record, "filename", xt_string_from_cstr(filename != NULL ? filename : ""));
  return record;
}

static void xt_fs_watch_settle_pending(xt_fs_watch_wrapper *wrapper, xt_value value) {
  if (xt_is_promise(wrapper->pending)) xt_promise_fulfill(wrapper->pending, value);
  wrapper->pending = XT_UNDEFINED;
}

static void xt_fs_watch_reject_pending(xt_fs_watch_wrapper *wrapper, xt_value reason) {
  if (xt_is_promise(wrapper->pending)) xt_promise_reject_value(wrapper->pending, reason);
  wrapper->pending = XT_UNDEFINED;
}

/* -- event delivery (main thread, called by the backend) ------------------- */

static void xt_fs_watch_deliver_event(void *userdata, const char *event_type, const char *filename) {
  xt_fs_watch_wrapper *wrapper = (xt_fs_watch_wrapper *)userdata;
  if (wrapper == NULL || wrapper->closed) return;
  if (!wrapper->iterator) {
    xt_value args[2];
    args[0] = xt_string_from_cstr(event_type);
    args[1] = xt_string_from_cstr(filename != NULL ? filename : "");
    xt_node_emit(wrapper->object, "change", 2, args);
    return;
  }
  xt_value record = xt_fs_watch_record(event_type, filename);
  if (xt_is_promise(wrapper->pending)) {
    xt_promise_fulfill(wrapper->pending, xt_fs_watch_step(record, 0));
    wrapper->pending = XT_UNDEFINED;
    if (wrapper->backend != NULL) xt_fs_watch_backend_deactivate(wrapper->backend);
    return;
  }
  xt_array_push(wrapper->queue, record);
}

/* -- shared teardown ------------------------------------------------------- */

static void xt_fs_watch_detach_signal(xt_fs_watch_wrapper *wrapper) {
  if (XT_IS_FUNCTION(wrapper->signal_listener)) xt_fs_signal_forget(wrapper->signal, wrapper->signal_listener);
  wrapper->signal_listener = XT_UNDEFINED;
}

static void xt_fs_watch_stop(xt_fs_watch_wrapper *wrapper) {
  if (wrapper->backend != NULL) {
    xt_fs_watch_backend_stop(wrapper->backend);
    wrapper->backend = NULL;
  }
}

/* -- FSWatcher (`fs.watch`) ------------------------------------------------ */

static xt_value xt_fs_watch_close_method(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  xt_fs_watch_wrapper *wrapper = xt_fs_watch_wrapper_of(thisValue);
  if (wrapper == NULL || wrapper->closed) return thisValue;
  wrapper->closed = 1;
  xt_fs_watch_stop(wrapper);
  xt_fs_watch_detach_signal(wrapper);
  xt_node_emit0(thisValue, "close");
  xt_fs_watch_unlink(wrapper);
  wrapper->object = XT_UNDEFINED;
  return thisValue;
}

/* `watcher.ref()`/`unref()`: the polling backend keeps the process alive while
 * a watcher exists (like Node), so both are accepted no-ops. */
static xt_value xt_fs_watch_ref_method(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  return thisValue;
}

static xt_value xt_fs_watch_abort_fire(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_fs_watch_wrapper *wrapper = (xt_fs_watch_wrapper *)(uintptr_t)xt_to_number(xt_closure_env(env, 0));
  xt_value signal = xt_closure_env(env, 1);
  if (wrapper == NULL || wrapper->closed) return XT_UNDEFINED;
  xt_value reason = xt_fs_abort_reason(signal);
  if (wrapper->iterator) {
    wrapper->closed = 1;
    xt_fs_watch_stop(wrapper);
    wrapper->signal_listener = XT_UNDEFINED;
    if (xt_is_promise(wrapper->pending)) {
      xt_fs_watch_reject_pending(wrapper, reason);
      wrapper->error_reported = 1;
    } else if (!wrapper->error_reported) {
      wrapper->error = reason;
    }
    return XT_UNDEFINED;
  }
  wrapper->closed = 1;
  xt_fs_watch_stop(wrapper);
  wrapper->signal_listener = XT_UNDEFINED;
  /* Node's FSWatcher reports an aborted signal by closing, not with an
   * `error` event. */
  xt_node_emit0(wrapper->object, "close");
  xt_fs_watch_unlink(wrapper);
  wrapper->object = XT_UNDEFINED;
  return XT_UNDEFINED;
}

/* Attach `signal`; returns 0 when it had already aborted. */
static int xt_fs_watch_attach_signal(xt_fs_watch_wrapper *wrapper, xt_value signal) {
  if (!XT_IS_OBJECT(signal)) return 1;
  wrapper->signal = signal;
  if (xt_fs_signal_is_aborted(signal)) return 0;
  xt_value environment[2] = {xt_number((double)(uintptr_t)wrapper), signal};
  xt_value listener = xt_closure_new((void *)xt_fs_watch_abort_fire, 2, environment);
  wrapper->signal_listener = listener;
  xt_fs_signal_listen(signal, listener);
  return 1;
}

static xt_value xt_fs_watch_option(xt_value options, const char *key) {
  if (!XT_IS_OBJECT(options)) return XT_UNDEFINED;
  return xt_object_get_cstr(options, key);
}

static xt_value xt_fs_watch_start_error(int err, const char *path) { return xt_fs_error_object(err, "watch", path); }

xt_value xt_node_watch(int32_t argc, xt_value *argv) {
  if (argc < 1) {
    xt_value message = xt_string_from_cstr("The \"filename\" argument must be of type string");
    xt_throw(xt_type_error_ctor(1, &message));
    return XT_UNDEFINED;
  }
  xt_value pathValue = xt_to_string(argv[0]);
  const char *path = xt_string_data(pathValue);
  if (path == NULL) {
    xt_fs_raise_errno(EINVAL, "watch", NULL);
    return XT_UNDEFINED;
  }
  xt_value options = XT_UNDEFINED;
  xt_value listener = XT_UNDEFINED;
  for (int32_t i = 1; i < argc; i++) {
    if (XT_IS_FUNCTION(argv[i])) listener = argv[i];
    else if (XT_IS_OBJECT(argv[i])) options = argv[i];
  }
  int recursive = xt_truthy(xt_fs_watch_option(options, "recursive")) ? 1 : 0;
  xt_value signal = xt_fs_option_signal(options);
  xt_fs_watch_wrapper *wrapper = (xt_fs_watch_wrapper *)calloc(1, sizeof(xt_fs_watch_wrapper));
  if (wrapper == NULL) {
    xt_fs_raise_errno(ENOMEM, "watch", path);
    return XT_UNDEFINED;
  }
  wrapper->pending = XT_UNDEFINED;
  wrapper->queue = XT_UNDEFINED;
  wrapper->signal = XT_UNDEFINED;
  wrapper->signal_listener = XT_UNDEFINED;
  wrapper->error = XT_UNDEFINED;
  int error = 0;
  wrapper->backend = xt_fs_watch_backend_start(path, recursive, XT_FS_WATCH_POLL_MS, xt_fs_watch_deliver_event,
                                                wrapper, &error);
  if (wrapper->backend == NULL) {
    free(wrapper);
    xt_fs_raise_errno(error ? error : EINVAL, "watch", path);
    return XT_UNDEFINED;
  }
  xt_value watcher = xt_object_new();
  xt_node_install_emitter(watcher);
  xt_node_define_method(watcher, "close", (void *)xt_fs_watch_close_method);
  xt_node_define_method(watcher, "ref", (void *)xt_fs_watch_ref_method);
  xt_node_define_method(watcher, "unref", (void *)xt_fs_watch_ref_method);
  xt_node_set(watcher, "__xt_watch", xt_number((double)(uintptr_t)wrapper));
  xt_node_set(watcher, "path", xt_string_from_cstr(path));
  wrapper->object = watcher;
  xt_fs_watch_link(wrapper);
  if (XT_IS_FUNCTION(listener)) {
    xt_value args[2] = {xt_string_from_cstr("change"), listener};
    xt_node_on_impl(watcher, XT_UNDEFINED, 2, args);
  }
  if (!xt_fs_watch_attach_signal(wrapper, signal)) {
    xt_value reason = xt_fs_abort_reason(signal);
    wrapper->closed = 1;
    xt_fs_watch_stop(wrapper);
    xt_node_emit1(watcher, "error", reason);
    xt_node_emit0(watcher, "close");
    xt_fs_watch_unlink(wrapper);
    wrapper->object = XT_UNDEFINED;
  }
  if (!wrapper->closed && wrapper->backend != NULL) xt_fs_watch_backend_activate(wrapper->backend);
  return watcher;
}

/* -- async iterator (`fs.promises.watch`) ---------------------------------- */

static xt_value xt_fs_watch_iterate_next(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  xt_fs_watch_wrapper *wrapper = xt_fs_watch_wrapper_of(thisValue);
  if (wrapper == NULL) return xt_promise_resolve(xt_fs_watch_step(XT_UNDEFINED, 1));
  if (XT_IS_ARRAY(wrapper->queue) && xt_to_number(xt_array_length(wrapper->queue)) > 0) {
    xt_value record = xt_array_get(wrapper->queue, xt_number(0));
    xt_value rest = xt_array_new(0, NULL);
    int32_t count = (int32_t)xt_to_number(xt_array_length(wrapper->queue));
    for (int32_t i = 1; i < count; i++) xt_array_push(rest, xt_array_get(wrapper->queue, xt_number((double)i)));
    wrapper->queue = rest;
    return xt_promise_resolve(xt_fs_watch_step(record, 0));
  }
  if (!wrapper->error_reported && !xt_truthy(xt_is_nullish(wrapper->error))) {
    xt_value error = wrapper->error;
    wrapper->error_reported = 1;
    wrapper->closed = 1;
    xt_fs_watch_stop(wrapper);
    return xt_promise_reject(error);
  }
  if (wrapper->closed || wrapper->backend == NULL) {
    return xt_promise_resolve(xt_fs_watch_step(XT_UNDEFINED, 1));
  }
  if (xt_is_promise(wrapper->pending)) return wrapper->pending;
  xt_value promise = xt_promise_create();
  wrapper->pending = promise;
  /* Keep the process alive only while the consumer is actually waiting. */
  if (wrapper->backend != NULL) xt_fs_watch_backend_activate(wrapper->backend);
  return promise;
}

static xt_value xt_fs_watch_iterate_return(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  xt_fs_watch_wrapper *wrapper = xt_fs_watch_wrapper_of(thisValue);
  if (wrapper != NULL && !wrapper->closed) {
    wrapper->closed = 1;
    xt_fs_watch_stop(wrapper);
    xt_fs_watch_detach_signal(wrapper);
    xt_fs_watch_settle_pending(wrapper, xt_fs_watch_step(XT_UNDEFINED, 1));
    xt_fs_watch_unlink(wrapper);
    wrapper->object = XT_UNDEFINED;
  }
  return xt_promise_resolve(xt_fs_watch_step(XT_UNDEFINED, 1));
}

/* `fs.promises.watch(path[, options])`: Node returns an async iterator
 * synchronously (not a promise). A missing path is reported by the first
 * `next()` rejection instead of throwing here. */
xt_value xt_node_fs_watch_iterate(int32_t argc, xt_value *argv) {
  const char *path = argc > 0 ? xt_string_data(xt_to_string(argv[0])) : NULL;
  if (path == NULL) {
    xt_value message = xt_string_from_cstr("The \"filename\" argument must be of type string");
    xt_throw(xt_type_error_ctor(1, &message));
    return XT_UNDEFINED;
  }
  xt_value options = argc > 1 ? argv[1] : XT_UNDEFINED;
  int recursive = xt_truthy(xt_fs_watch_option(options, "recursive")) ? 1 : 0;
  xt_value signal = xt_fs_option_signal(options);
  xt_fs_watch_wrapper *wrapper = (xt_fs_watch_wrapper *)calloc(1, sizeof(xt_fs_watch_wrapper));
  if (wrapper == NULL) {
    xt_value message = xt_string_from_cstr("out of memory");
    xt_throw(xt_error_ctor_by_name(xt_string_from_cstr("Error"), 1, &message));
    return XT_UNDEFINED;
  }
  wrapper->iterator = 1;
  wrapper->pending = XT_UNDEFINED;
  wrapper->queue = xt_array_new(0, NULL);
  wrapper->signal = XT_UNDEFINED;
  wrapper->signal_listener = XT_UNDEFINED;
  wrapper->error = XT_UNDEFINED;
  int error = 0;
  wrapper->backend = xt_fs_watch_backend_start(path, recursive, XT_FS_WATCH_POLL_MS, xt_fs_watch_deliver_event,
                                                wrapper, &error);
  if (wrapper->backend == NULL) wrapper->error = xt_fs_watch_start_error(error ? error : EINVAL, path);

  xt_value iterator = xt_object_new();
  xt_node_set(iterator, "__xt_watch", xt_number((double)(uintptr_t)wrapper));
  xt_node_define_method(iterator, "next", (void *)xt_fs_watch_iterate_next);
  xt_node_define_method(iterator, "return", (void *)xt_fs_watch_iterate_return);
  xt_object_set(iterator, xt_symbol_well_known("asyncIterator"), xt_async_iterator_method());
  wrapper->object = iterator;
  xt_fs_watch_link(wrapper);
  if (wrapper->backend == NULL) {
    wrapper->error_reported = 0;
    return iterator;
  }
  if (!xt_fs_watch_attach_signal(wrapper, signal)) {
    wrapper->error = xt_fs_abort_reason(signal);
    wrapper->error_reported = 0;
    wrapper->closed = 1;
    xt_fs_watch_stop(wrapper);
  }
  return iterator;
}

/* -- inert `watchFile` surface --------------------------------------------- */

xt_value xt_node_watch_file(int32_t argc, xt_value *argv) {
  xt_value filename = argc > 0 ? argv[0] : XT_UNDEFINED;
  xt_value watcher = xt_object_new();
  xt_node_install_emitter(watcher);
  xt_node_define_method(watcher, "close", (void *)xt_fs_watch_ref_method);
  if (XT_IS_STRING(filename)) xt_node_set(watcher, "path", filename);
  xt_node_set(watcher, "kind", xt_string_from_cstr("file"));
  return watcher;
}

xt_value xt_node_unwatch_file(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_undefined();
}
