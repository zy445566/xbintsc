/*
 * Lifecycle helpers for asynchronous `fs/promises` jobs.
 *
 * Allocation, submission, failure bookkeeping and release are shared by the
 * argument marshalling (async_api.c), the FileHandle surface (async_fh.c), the
 * worker (async_worker.c) and the completion handler (async_complete.c).
 */

#include "async_job.h"

#include <errno.h>

char *xt_fs_copy_cstr(const char *text) {
  if (!text) return NULL;
  size_t length = strlen(text);
  char *copy = (char *)malloc(length + 1);
  if (!copy) return NULL;
  memcpy(copy, text, length + 1);
  return copy;
}

char *xt_fs_take_string(xt_value value) {
  if (XT_IS_UNDEFINED(value) || XT_IS_NULL(value)) return NULL;
  xt_value text = xt_to_string(value);
  const char *data = xt_string_data(text);
  if (!data) return NULL;
  size_t length = (size_t)xt_string_length_value(text);
  char *copy = (char *)malloc(length + 1);
  if (!copy) return NULL;
  memcpy(copy, data, length);
  copy[length] = '\0';
  return copy;
}

xt_fs_job *xt_fs_job_new(xt_fs_job_kind kind) {
  xt_fs_job *job = (xt_fs_job *)calloc(1, sizeof(xt_fs_job));
  if (!job) abort();
  job->base.run = xt_fs_job_run;
  job->base.complete = xt_fs_job_complete;
  job->base.release = xt_fs_job_release;
  job->kind = kind;
  job->fd = -1;
  return job;
}

/* -- AbortSignal ----------------------------------------------------------- */

/* The runtime's `AbortError`, matching the platform default reason. */
static xt_value xt_fs_abort_error(void) {
  xt_value message = xt_string_from_cstr("The operation was aborted");
  xt_value error = xt_error_ctor_by_name(xt_string_from_cstr("Error"), 1, &message);
  if (XT_IS_OBJECT(error)) {
    xt_object_set(error, xt_string_from_cstr("name"), xt_string_from_cstr("AbortError"));
  }
  return error;
}

xt_value xt_fs_option_signal(xt_value options) {
  if (!XT_IS_OBJECT(options)) return XT_UNDEFINED;
  return xt_object_get_cstr(options, "signal");
}

xt_value xt_fs_abort_reason(xt_value signal) {
  if (XT_IS_OBJECT(signal)) {
    xt_value reason = xt_object_get_cstr(signal, "__reason");
    if (!xt_truthy(xt_is_nullish(reason))) return reason;
  }
  return xt_fs_abort_error();
}

/* Runs on the main thread when the signal fires: reject the pending promise
 * once and let the worker's eventual completion be discarded. */
static xt_value xt_fs_abort_bridge(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_fs_job *job = (xt_fs_job *)(uintptr_t)xt_to_number(xt_closure_env(env, 0));
  if (!job || job->aborted) return XT_UNDEFINED;
  job->aborted = 1;
  xt_promise_reject_value(job->base.roots[0], xt_fs_abort_reason(job->base.roots[2]));
  return XT_UNDEFINED;
}

/* Register the abort listener. Returns 0 when the signal had already aborted
 * (the job must then be released and its promise rejected by the caller). */
static int xt_fs_signal_watch(xt_fs_job *job, xt_value signal) {
  if (!XT_IS_OBJECT(signal)) return 1;
  job->base.roots[2] = signal;
  if (xt_truthy(xt_object_get_cstr(signal, "__aborted"))) {
    job->aborted = 1;
    return 0;
  }
  xt_value listenerEnv[1] = {xt_number((double)(uintptr_t)job)};
  xt_value listener = xt_closure_new((void *)xt_fs_abort_bridge, 1, listenerEnv);
  job->base.roots[3] = listener;
  xt_value listeners = xt_object_get_cstr(signal, "__listeners");
  if (!XT_IS_ARRAY(listeners)) {
    listeners = xt_array_new(0, NULL);
    xt_object_set(signal, xt_string_from_cstr("__listeners"), listeners);
  }
  xt_value entry = xt_object_new();
  xt_object_set(entry, xt_string_from_cstr("fn"), listener);
  xt_object_set(entry, xt_string_from_cstr("once"), XT_FALSE);
  xt_array_push(listeners, entry);
  return 1;
}

/* Drop the listener a completed job registered, so the signal does not keep
 * the job's closure (and the freed pointer it carries) alive. */
static void xt_fs_signal_detach(xt_fs_job *job) {
  xt_value signal = job->base.roots[2];
  xt_value listener = job->base.roots[3];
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

xt_value xt_fs_job_submit(xt_fs_job *job) {
  if (!xt_fs_signal_watch(job, job->base.roots[2])) {
    xt_value reason = xt_fs_abort_reason(job->base.roots[2]);
    /* The promise was never created; release the job without touching roots. */
    job->base.roots[2] = XT_UNDEFINED;
    xt_fs_job_release(&job->base);
    return xt_promise_reject(reason);
  }
  xt_value promise = xt_promise_create();
  job->base.roots[0] = promise;
  xt_async_submit(&job->base);
  return promise;
}

/* Record the errno of a just-failed worker syscall. `error_path` aliases a
 * job-owned string, so release() must not free it separately. */
void xt_fs_job_fail(xt_fs_job *job, int err, const char *syscall, const char *path) {
  job->err = err ? err : EIO;
  job->syscall = syscall;
  job->error_path = (char *)path;
}

void xt_fs_job_release(xt_async_job *base) {
  xt_fs_job *job = (xt_fs_job *)base;
  xt_fs_signal_detach(job);
  free(job->path);
  free(job->path2);
  free(job->text);
  if (job->patterns) {
    for (size_t i = 0; i < job->pattern_count; i++) free(job->patterns[i]);
    free(job->patterns);
  }
  free(job->data);
  free(job->bytes);
  free(job->string);
  if (job->entries) {
    for (size_t i = 0; i < job->entry_count; i++) {
      free(job->entries[i].name);
      if (job->entries[i].bare != job->entries[i].name) free(job->entries[i].bare);
    }
    free(job->entries);
  }
  free(job);
}
