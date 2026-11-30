/*
 * `fs.createReadStream` / `fs.createWriteStream` for xbintsc.
 *
 * xbintsc has no asynchronous file streaming. These factories return real
 * node-stream objects (the `stream` extension's prototype) whose file access is
 * performed synchronously on demand:
 *
 *   - a read stream opens its path on the first `next()` / `data` listener and
 *     reads `highWaterMark` bytes at a time, so `for await`, `yield*`, `.on("data")`
 *     and `stream/promises` all see the same chunks;
 *   - a write stream opens its path on the first `write()` / `end()` and writes
 *     each chunk immediately, emitting `open` / `finish` / `close` / `error`.
 *
 * The objects keep the original `_path` / `_kind` properties too: the
 * `stream/promises` pipeline drains descriptors by path rather than through the
 * stream methods (see `runtime/ext_node/stream/pipeline.c`).
 */

#include "rt.h"
#include "fs_common.h"
#include "../node_common.h"

/* From `runtime/ext_node/stream/stream.c`. */
xt_value xt_node_stream_proto(void);
xt_value xt_stream_new_readable(void);
xt_value xt_stream_new_writable(void);

/* -- small helpers -------------------------------------------------------- */

static long long xt_fs_option_int(xt_value options, const char *key, long long fallback) {
  if (!XT_IS_OBJECT(options)) return fallback;
  xt_value value = xt_object_get_cstr(options, key);
  if (xt_truthy(xt_is_nullish(value))) return fallback;
  return (long long)xt_to_number(value);
}

static int xt_fs_option_bool(xt_value options, const char *key, int fallback) {
  if (!XT_IS_OBJECT(options)) return fallback;
  xt_value value = xt_object_get_cstr(options, key);
  if (xt_truthy(xt_is_nullish(value))) return fallback;
  return xt_truthy(value);
}

static xt_value xt_fs_stream_noop(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)env;
  (void)argc;
  (void)argv;
  return xt_undefined();
}

static xt_value xt_fs_stream_step(xt_value value, int done) {
  xt_value result = xt_object_new();
  xt_node_set(result, "value", done ? XT_UNDEFINED : value);
  xt_node_set(result, "done", done ? XT_TRUE : XT_FALSE);
  return result;
}

/* -- read stream ---------------------------------------------------------- */

static xt_value xt_fs_read_stream_next(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv);

static int xt_fs_read_stream_open(xt_value stream) {
  xt_value fdValue = xt_node_get(stream, "__fd");
  if (XT_IS_NUMBER(fdValue) && xt_to_number(fdValue) >= 0) return 1;
  if (xt_truthy(xt_node_get(stream, "__failed"))) return 0;
  xt_value pathValue = xt_node_get(stream, "_path");
  const char *path = xt_string_data(xt_to_string(pathValue));
  if (!path) return 0;
  int fd = XT_FS_OPEN(path, XT_FS_RDONLY | XT_FS_BINARY_FLAG, 0);
  if (fd < 0) {
    xt_node_set(stream, "__failed", XT_TRUE);
    xt_node_emit1(stream, "error", xt_fs_error_object(errno, "open", path));
    return 0;
  }
  xt_node_set(stream, "__fd", xt_number((double)fd));
  xt_node_emit0(stream, "open");
  return 1;
}

static void xt_fs_stream_close_fd(xt_value stream) {
  xt_value fdValue = xt_node_get(stream, "__fd");
  if (XT_IS_NUMBER(fdValue)) {
    int fd = (int)xt_to_number(fdValue);
    if (fd >= 0) XT_FS_CLOSE(fd);
  }
  xt_node_set(stream, "__fd", xt_number(-1));
}

static void xt_fs_read_stream_finish(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__ended"))) return;
  xt_node_set(stream, "__ended", XT_TRUE);
  if (xt_truthy(xt_node_get(stream, "__ownFd"))) xt_fs_stream_close_fd(stream);
  xt_node_emit0(stream, "end");
  xt_node_emit0(stream, "close");
}

static xt_value xt_fs_read_stream_next(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (xt_truthy(xt_node_get(thisValue, "__ended"))) return xt_fs_stream_step(XT_UNDEFINED, 1);
  if (!xt_fs_read_stream_open(thisValue)) {
    xt_node_set(thisValue, "__ended", XT_TRUE);
    return xt_fs_stream_step(XT_UNDEFINED, 1);
  }
  long long position = (long long)xt_to_number(xt_node_get(thisValue, "__pos"));
  long long end = (long long)xt_to_number(xt_node_get(thisValue, "__end"));
  size_t chunkSize = (size_t)xt_to_number(xt_node_get(thisValue, "__chunk"));
  xt_value encodingValue = xt_node_get(thisValue, "__encoding");
  const char *encoding = XT_IS_STRING(encodingValue) ? xt_string_data(encodingValue) : NULL;
  int done = 0;
  xt_value chunk = xt_fs_read_chunk((int)xt_to_number(xt_node_get(thisValue, "__fd")), &position, end,
                                    chunkSize, encoding, &done);
  xt_node_set(thisValue, "__pos", xt_number((double)position));
  if (done) {
    xt_fs_read_stream_finish(thisValue);
    return xt_fs_stream_step(XT_UNDEFINED, 1);
  }
  return xt_fs_stream_step(chunk, 0);
}

/* Pump a path-backed read stream into its `data` listeners. The stream is
 * synchronous, so attaching a data listener starts the read; each chunk is
 * delivered before the next read, and `end`/`close` follow EOF. */
static void xt_fs_read_stream_pump(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__pumping")) || xt_truthy(xt_node_get(stream, "__ended"))) return;
  xt_node_set(stream, "__pumping", XT_TRUE);
  xt_value nextFn = xt_object_get_cstr(stream, "next");
  for (;;) {
    xt_value step = xt_call_with_this(nextFn, stream, 0, NULL);
    if (xt_truthy(xt_object_get_cstr(step, "done"))) break;
    xt_node_emit1(stream, "data", xt_object_get_cstr(step, "value"));
  }
  xt_node_set(stream, "__pumping", XT_FALSE);
  xt_fs_read_stream_finish(stream);
}

static xt_value xt_fs_read_stream_on(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  xt_value base = xt_object_get_cstr(xt_node_stream_proto(), "on");
  xt_value result = xt_call_with_this(base, thisValue, argc, argv);
  const char *event = argc > 0 ? xt_node_cstr(argv[0]) : NULL;
  if (event && (strcmp(event, "data") == 0 || strcmp(event, "readable") == 0)) {
    xt_fs_read_stream_pump(thisValue);
  }
  return result;
}

static xt_value xt_fs_read_stream_pipe(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  xt_value base = xt_object_get_cstr(xt_node_stream_proto(), "pipe");
  xt_value result = xt_call_with_this(base, thisValue, argc, argv);
  xt_fs_read_stream_pump(thisValue);
  return result;
}

static xt_value xt_fs_read_stream_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (!xt_truthy(xt_node_get(thisValue, "__ended"))) {
    xt_node_set(thisValue, "__ended", XT_TRUE);
    xt_fs_stream_close_fd(thisValue);
    xt_node_emit0(thisValue, "close");
  }
  return thisValue;
}

xt_value xt_node_create_read_stream(int32_t argc, xt_value *argv) {
  const char *path = argc > 0 ? xt_string_data(xt_to_string(argv[0])) : NULL;
  if (!path) return xt_undefined();
  xt_value options = argc > 1 ? argv[1] : XT_UNDEFINED;
  xt_value stream = xt_stream_new_readable();
  xt_node_set(stream, "_kind", xt_string_from_cstr("readStream"));
  xt_node_set(stream, "_path", xt_string_from_cstr(path));
  xt_node_set(stream, "__fd", xt_number(-1));
  xt_node_set(stream, "__pos", xt_number((double)xt_fs_option_int(options, "start", 0)));
  xt_node_set(stream, "__end", xt_number((double)xt_fs_option_int(options, "end", -1)));
  xt_node_set(stream, "__chunk", xt_number((double)xt_fs_option_int(options, "highWaterMark", 65536)));
  xt_node_set(stream, "__ownFd", xt_fs_option_bool(options, "autoClose", 1) ? XT_TRUE : XT_FALSE);
  xt_node_set(stream, "__ended", XT_FALSE);
  xt_node_set(stream, "__pumping", XT_FALSE);
  xt_node_set(stream, "__failed", XT_FALSE);
  const char *encoding = xt_fs_encoding(options);
  if (encoding != NULL) xt_node_set(stream, "__encoding", xt_string_from_cstr(encoding));

  xt_node_define_method(stream, "next", (void *)xt_fs_read_stream_next);
  xt_node_define_method(stream, "on", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "addListener", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "once", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "pipe", (void *)xt_fs_read_stream_pipe);
  xt_node_define_method(stream, "destroy", (void *)xt_fs_read_stream_destroy);
  xt_object_set(stream, xt_symbol_well_known("asyncIterator"), xt_async_iterator_method());
  return stream;
}

/* -- write stream --------------------------------------------------------- */

static int xt_fs_write_stream_open(xt_value stream) {
  xt_value fdValue = xt_node_get(stream, "__fd");
  if (XT_IS_NUMBER(fdValue) && xt_to_number(fdValue) >= 0) return 1;
  if (xt_truthy(xt_node_get(stream, "__failed"))) return 0;
  xt_value pathValue = xt_node_get(stream, "_path");
  const char *path = xt_string_data(xt_to_string(pathValue));
  if (!path) return 0;
  int flags = (int)xt_to_number(xt_node_get(stream, "__flags"));
  int mode = (int)xt_to_number(xt_node_get(stream, "__mode"));
  int fd = XT_FS_OPEN(path, flags, mode);
  if (fd < 0) {
    xt_node_set(stream, "__failed", XT_TRUE);
    xt_node_set(stream, "writable", XT_FALSE);
    xt_node_emit1(stream, "error", xt_fs_error_object(errno, "open", path));
    return 0;
  }
  xt_node_set(stream, "__fd", xt_number((double)fd));
  xt_node_emit0(stream, "open");
  return 1;
}

static int xt_fs_write_all(int fd, const unsigned char *data, size_t length) {
  size_t written = 0;
  while (written < length) {
    ssize_t count = XT_FS_WRITE(fd, data + written, (unsigned int)(length - written));
    if (count <= 0) return 0;
    written += (size_t)count;
  }
  return 1;
}

/* `__write` hook called by the node-stream `write` method. */
static xt_value xt_fs_write_stream_hook(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  if (argc < 1) return xt_undefined();
  if (!xt_fs_write_stream_open(thisValue)) return xt_undefined();
  if (xt_truthy(xt_node_get(thisValue, "__failed"))) return xt_undefined();

  size_t length = 0;
  int isBuffer = xt_node_is_buffer(argv[0]);
  unsigned char *bytes = NULL;
  if (isBuffer) {
    bytes = xt_node_buffer_bytes(argv[0], &length);
  } else {
    xt_value text = xt_to_string(argv[0]);
    const char *data = xt_string_data(text);
    int32_t dataLength = xt_string_length_value(text);
    if (data != NULL && dataLength >= 0) {
      bytes = xt_fs_decode_text(data, (size_t)dataLength, argc > 1 ? xt_fs_encoding(argv[1]) : NULL, &length);
    }
  }
  if (bytes == NULL) return xt_undefined();

  int fd = (int)xt_to_number(xt_node_get(thisValue, "__fd"));
  if (!xt_fs_write_all(fd, bytes, length)) {
    int err = errno;
    xt_fs_stream_close_fd(thisValue);
    xt_node_set(thisValue, "__failed", XT_TRUE);
    xt_node_set(thisValue, "writable", XT_FALSE);
    xt_node_set(thisValue, "destroyed", XT_TRUE);
    xt_node_emit1(thisValue, "error", xt_fs_error_object(err, "write", xt_string_data(xt_to_string(xt_node_get(thisValue, "_path")))));
  }
  free(bytes);
  return xt_undefined();
}

static void xt_fs_write_stream_close(xt_value stream) {
  xt_fs_stream_close_fd(stream);
  xt_node_set(stream, "writable", XT_FALSE);
  xt_node_set(stream, "destroyed", XT_TRUE);
}

static xt_value xt_fs_write_stream_end(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  if (argc > 0 && !xt_truthy(xt_is_nullish(argv[0]))) {
    xt_value base = xt_object_get_cstr(xt_node_stream_proto(), "write");
    xt_call_with_this(base, thisValue, 1, argv);
  }
  xt_fs_write_stream_open(thisValue);
  xt_fs_write_stream_close(thisValue);
  xt_node_emit0(thisValue, "finish");
  xt_node_emit0(thisValue, "close");
  for (int32_t i = 0; i < argc; i++) {
    if (XT_IS_FUNCTION(argv[i])) {
      xt_call_with_this(argv[i], XT_UNDEFINED, 0, NULL);
      break;
    }
  }
  return thisValue;
}

static xt_value xt_fs_write_stream_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (!xt_truthy(xt_node_get(thisValue, "destroyed"))) {
    xt_fs_write_stream_close(thisValue);
    xt_node_emit0(thisValue, "close");
  }
  return thisValue;
}

xt_value xt_node_create_write_stream(int32_t argc, xt_value *argv) {
  const char *path = argc > 0 ? xt_string_data(xt_to_string(argv[0])) : NULL;
  if (!path) return xt_undefined();
  xt_value options = argc > 1 ? argv[1] : XT_UNDEFINED;
  xt_value stream = xt_stream_new_writable();
  xt_node_set(stream, "_kind", xt_string_from_cstr("writeStream"));
  xt_node_set(stream, "_path", xt_string_from_cstr(path));
  xt_node_set(stream, "__fd", xt_number(-1));
  xt_node_set(stream, "__failed", XT_FALSE);
  xt_node_set(stream, "writable", XT_TRUE);
  xt_node_set(stream, "destroyed", XT_FALSE);

  xt_value flagsValue = XT_IS_OBJECT(options) ? xt_object_get_cstr(options, "flags") : XT_UNDEFINED;
  if (xt_truthy(xt_is_nullish(flagsValue))) flagsValue = xt_string_from_cstr("w");
  xt_node_set(stream, "__flags", xt_number((double)xt_fs_parse_flags(flagsValue)));
  xt_node_set(stream, "__mode",
              xt_number((double)xt_fs_option_int(options, "mode", 0666)));

  xt_node_set(stream, "__write", xt_closure_new((void *)xt_fs_write_stream_hook, 0, NULL));
  xt_node_define_method(stream, "end", (void *)xt_fs_write_stream_end);
  xt_node_define_method(stream, "destroy", (void *)xt_fs_write_stream_destroy);
  /* The node-stream `write` emits `drain` after every chunk. Without a
   * listener the emitter buffers each one, so keep a no-op listener. */
  xt_value drainArgs[2];
  drainArgs[0] = xt_string_from_cstr("drain");
  drainArgs[1] = xt_closure_new((void *)xt_fs_stream_noop, 0, NULL);
  xt_node_on_impl(stream, XT_UNDEFINED, 2, drainArgs);
  return stream;
}
