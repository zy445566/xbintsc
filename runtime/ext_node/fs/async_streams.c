/*
 * `FileHandle` streams for `fs/promises`.
 *
 * `createReadStream` / `createWriteStream` / `readableWebStream` are real
 * asynchronous streams: every chunk read or written is a job on the async I/O
 * pool, so a slow filesystem does not block timers, sockets or other awaits.
 * The objects are node-stream objects (the `stream` extension prototype), so
 * `on("data")`, `pipe`, `for await`, `yield*` and `ReadableStream.from` all work.
 *
 * Backpressure is explicit: `write()` returns false once the queued bytes reach
 * `highWaterMark`, and `drain` is emitted when the queue empties. A read stream
 * reads one chunk at a time; `pause()` stops the pump and `resume()` starts it.
 */

#include "async_job.h"

#include <errno.h>

/* From `runtime/ext_node/stream/stream.c` and the core web-stream runtime. */
xt_value xt_stream_new_readable(void);
xt_value xt_stream_new_writable(void);
xt_value xt_node_stream_proto(void);
xt_value xt_streams_static(xt_value name, int32_t argc, xt_value *argv);

/* -- jobs ------------------------------------------------------------------ */

typedef enum {
  XT_FS_STREAM_JOB_READ,
  XT_FS_STREAM_JOB_WRITE,
  XT_FS_STREAM_JOB_SYNC,
} xt_fs_stream_job_kind;

typedef struct {
  xt_async_job base;
  xt_fs_stream_job_kind kind;
  int fd;
  long long position;
  long long end;
  size_t length;
  unsigned char *data;
  size_t data_length;
  /* results */
  unsigned char *bytes;
  size_t bytes_length;
  int err;
  int eof;
  long long written;
} xt_fs_stream_job;

static void xt_fs_stream_job_run(xt_async_job *base);
static void xt_fs_stream_job_complete(xt_async_job *base);
static void xt_fs_stream_job_release(xt_async_job *base);
static void xt_fs_read_stream_complete(xt_fs_stream_job *job);
static void xt_fs_write_stream_complete(xt_fs_stream_job *job);
static void xt_fs_write_stream_sync_complete(xt_fs_stream_job *job);

static xt_fs_stream_job *xt_fs_stream_job_new(xt_fs_stream_job_kind kind) {
  xt_fs_stream_job *job = (xt_fs_stream_job *)calloc(1, sizeof(xt_fs_stream_job));
  if (!job) abort();
  job->base.run = xt_fs_stream_job_run;
  job->base.complete = xt_fs_stream_job_complete;
  job->base.release = xt_fs_stream_job_release;
  job->kind = kind;
  job->fd = -1;
  job->position = -1;
  job->end = -1;
  return job;
}

static void xt_fs_stream_job_run(xt_async_job *base) {
  xt_fs_stream_job *job = (xt_fs_stream_job *)base;
  if (job->kind == XT_FS_STREAM_JOB_READ) {
    size_t want = job->length;
    if (job->position >= 0 && job->end >= 0) {
      long long remaining = job->end - job->position + 1;
      if (remaining <= 0) {
        job->eof = 1;
        return;
      }
      if ((long long)want > remaining) want = (size_t)remaining;
    }
    if (want == 0) {
      job->eof = 1;
      return;
    }
    unsigned char *bytes = (unsigned char *)malloc(want);
    if (!bytes) {
      job->err = ENOMEM;
      return;
    }
    ssize_t count = job->position >= 0 ? xt_fs_pread(job->fd, bytes, want, job->position)
                                      : XT_FS_READ(job->fd, bytes, (unsigned int)want);
    if (count < 0) {
      int saved = errno;
      free(bytes);
      job->err = saved ? saved : EIO;
      return;
    }
    if (count == 0) {
      free(bytes);
      job->eof = 1;
      return;
    }
    job->bytes = bytes;
    job->bytes_length = (size_t)count;
    return;
  }
  if (job->kind == XT_FS_STREAM_JOB_WRITE) {
    size_t written = 0;
    while (written < job->data_length) {
      size_t left = job->data_length - written;
      ssize_t count = job->position >= 0
                          ? xt_fs_pwrite(job->fd, job->data + written, left, job->position + (long long)written)
                          : XT_FS_WRITE(job->fd, job->data + written, (unsigned int)left);
      if (count <= 0) {
        job->err = errno ? errno : EIO;
        return;
      }
      written += (size_t)count;
    }
    job->written = (long long)written;
    return;
  }
#if defined(_WIN32)
  if (_commit(job->fd) != 0) job->err = errno ? errno : EIO;
#else
  if (fsync(job->fd) != 0) job->err = errno ? errno : EIO;
#endif
}

static void xt_fs_stream_job_release(xt_async_job *base) {
  xt_fs_stream_job *job = (xt_fs_stream_job *)base;
  free(job->data);
  free(job->bytes);
  free(job);
}

static void xt_fs_stream_job_complete(xt_async_job *base) {
  xt_fs_stream_job *job = (xt_fs_stream_job *)base;
  switch (job->kind) {
    case XT_FS_STREAM_JOB_READ: xt_fs_read_stream_complete(job); break;
    case XT_FS_STREAM_JOB_WRITE: xt_fs_write_stream_complete(job); break;
    case XT_FS_STREAM_JOB_SYNC: xt_fs_write_stream_sync_complete(job); break;
  }
}

/* -- shared helpers -------------------------------------------------------- */

static long long xt_fs_stream_option_int(xt_value options, const char *key, long long fallback) {
  if (!XT_IS_OBJECT(options)) return fallback;
  xt_value value = xt_object_get_cstr(options, key);
  if (xt_truthy(xt_is_nullish(value))) return fallback;
  return (long long)xt_to_number(value);
}

static int xt_fs_stream_option_bool(xt_value options, const char *key, int fallback) {
  if (!XT_IS_OBJECT(options)) return fallback;
  xt_value value = xt_object_get_cstr(options, key);
  if (xt_truthy(xt_is_nullish(value))) return fallback;
  return xt_truthy(value);
}

static int xt_fs_stream_has_option(xt_value options, const char *key) {
  if (!XT_IS_OBJECT(options)) return 0;
  return !xt_truthy(xt_is_nullish(xt_object_get_cstr(options, key)));
}

static xt_value xt_fs_stream_step(xt_value value, int done) {
  xt_value result = xt_object_new();
  xt_node_set(result, "value", done ? XT_UNDEFINED : value);
  xt_node_set(result, "done", done ? XT_TRUE : XT_FALSE);
  return result;
}

/* Consume a promise's handlers without reporting its derivative rejection. */
static void xt_fs_stream_then(xt_value promise, xt_value onValue, xt_value onError) {
  if (!xt_is_promise(promise)) return;
  int handled = 0;
  xt_value handlers[2] = {onValue, onError};
  xt_value chained = xt_promise_method(promise, "then", 2, handlers, &handled);
  if (xt_is_promise(chained)) xt_promise_observe_value(chained);
}

static void xt_fs_stream_call(xt_value callback, int32_t argc, xt_value *argv) {
  if (XT_IS_FUNCTION(callback)) xt_call_with_this(callback, XT_UNDEFINED, argc, argv);
}

static void xt_fs_stream_set_number(xt_value object, const char *key, double value) {
  xt_node_set(object, key, xt_number(value));
}

static xt_value xt_fs_stream_error_value(int err, const char *syscall) {
  return xt_fs_error_object(err ? err : EIO, syscall, NULL);
}

/* Detach and forget the abort listener, if the stream registered one. */
static void xt_fs_stream_detach_signal(xt_value stream) {
  xt_value signal = xt_node_get(stream, "__signal");
  xt_value listener = xt_node_get(stream, "__signalListener");
  if (XT_IS_FUNCTION(listener)) xt_fs_signal_forget(signal, listener);
  xt_node_set(stream, "__signalListener", XT_UNDEFINED);
}


/* The two stream implementations live in `parts/` to keep each file small. */
#include "parts/async-read-stream.inc"
#include "parts/async-write-stream.inc"
