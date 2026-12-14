/*
 * `stream/promises` (`pipeline`, `finished`) and the callback `stream.pipeline`
 * for xbintsc.
 *
 * The stream model is synchronous: producers push and consumers receive on the
 * calling stack, so the pipeline drains the source, applies each transform and
 * writes the destination before it returns. Sources and destinations may be
 * node-stream objects (`fs` streams, `Readable.from`, `PassThrough`, ...) or
 * zlib transform descriptors (`zlib.createGzip()` ...). Whole-buffer transforms
 * are byte-oriented (chunks are concatenated); `objectMode` and asynchronous
 * transform callbacks are not supported and are documented as limitations.
 *
 * Errors reject the promise (and call the callback form's callback) instead of
 * being swallowed, which is what Node callers expect.
 */

#include "../node_common.h"
#include "../zlib/zlib_codec.h"
#include "stream_kinds.h"

/* Cross-module helpers from `runtime/ext_node/buffer` and `stream.c`. */
int xt_node_is_buffer(xt_value value);
unsigned char *xt_node_buffer_bytes(xt_value value, size_t *outLength);
xt_value xt_node_buffer_new(const unsigned char *data, uint32_t length);
int xt_node_stream_kind_value(xt_value stream);

/* -- byte buffer ---------------------------------------------------------- */

typedef struct {
  unsigned char *data;
  size_t length;
  size_t capacity;
} xt_pipeline_buffer;

static int xt_pipeline_append(xt_pipeline_buffer *buffer, const unsigned char *bytes, size_t length) {
  if (length == 0) return 1;
  if (buffer->length + length > buffer->capacity) {
    size_t grown = buffer->capacity ? buffer->capacity : 256;
    while (grown < buffer->length + length) grown *= 2;
    unsigned char *resized = (unsigned char *)realloc(buffer->data, grown);
    if (!resized) return 0;
    buffer->data = resized;
    buffer->capacity = grown;
  }
  memcpy(buffer->data + buffer->length, bytes, length);
  buffer->length += length;
  return 1;
}

/* -- errors --------------------------------------------------------------- */

static xt_value xt_pipeline_error(const char *code, const char *message) {
  char text[512];
  snprintf(text, sizeof(text), "Error: %s", message);
  xt_value error = xt_error_from_message(text);
  xt_object_set(error, xt_string_from_cstr("code"), xt_string_from_cstr(code));
  return error;
}

static xt_value xt_pipeline_type_error(const char *message) {
  char text[512];
  snprintf(text, sizeof(text), "TypeError: %s", message);
  return xt_error_from_message(text);
}

static xt_value xt_pipeline_zlib_error(xt_zlib_status status) {
  const char *message = "invalid compressed data";
  const char *code = "Z_DATA_ERROR";
  if (status == XT_ZLIB_ERR_MEMORY) {
    message = "out of memory";
    code = "ERR_MEMORY";
  } else if (status == XT_ZLIB_ERR_UNSUPPORTED) {
    message = "compressed data needs the 'compression' link feature; run `npm run vendor` in a source checkout";
  } else if (status == XT_ZLIB_ERR_CODEC) {
    message = "the brotli/zstd codec is not linked into this binary";
  }
  return xt_pipeline_error(code, message);
}

/* -- stream property helpers ---------------------------------------------- */

static int xt_pipeline_truthy_prop(xt_value object, const char *key) {
  return xt_truthy(xt_object_get_cstr(object, key));
}

static const char *xt_pipeline_path(xt_value object) {
  if (!XT_IS_OBJECT(object)) return NULL;
  xt_value path = xt_object_get_cstr(object, "_path");
  return XT_IS_STRING(path) ? xt_string_data(path) : NULL;
}

static int xt_pipeline_readable(int kind) {
  return kind == XT_STREAM_READABLE || kind == XT_STREAM_DUPLEX || kind == XT_STREAM_TRANSFORM ||
         kind == XT_STREAM_PASSTHROUGH;
}

static int xt_pipeline_writable(int kind) {
  return kind == XT_STREAM_WRITABLE || kind == XT_STREAM_DUPLEX || kind == XT_STREAM_TRANSFORM ||
         kind == XT_STREAM_PASSTHROUGH;
}

static int xt_pipeline_finished(xt_value stream) {
  return xt_pipeline_truthy_prop(stream, "__ended") || xt_pipeline_truthy_prop(stream, "__writeEnded") ||
         xt_pipeline_truthy_prop(stream, "destroyed");
}

/* -- chunk collection ----------------------------------------------------- */

static xt_value xt_pipeline_collect_chunk(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value chunks = xt_closure_env(env, 0);
  xt_value chunk = xt_arg(argc, argv, 0);
  if (!xt_truthy(xt_is_nullish(chunk))) xt_array_push(chunks, chunk);
  return XT_UNDEFINED;
}

static xt_value xt_pipeline_capture_error(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value state = xt_closure_env(env, 0);
  if (!xt_truthy(xt_object_get_cstr(state, "error"))) {
    xt_value error = xt_arg(argc, argv, 0);
    xt_object_set(state, xt_string_from_cstr("error"), error);
  }
  return XT_UNDEFINED;
}

static void xt_pipeline_listen(xt_value stream, const char *event, xt_value listener) {
  xt_value on = xt_object_get_cstr(stream, "on");
  if (!XT_IS_FUNCTION(on)) return;
  xt_value args[2];
  args[0] = xt_string_from_cstr(event);
  args[1] = listener;
  xt_call_with_this(on, stream, 2, args);
}

/* Append one chunk (Buffer, typed array, or anything stringifiable) as bytes. */
static int xt_pipeline_append_chunk(xt_pipeline_buffer *buffer, xt_value chunk) {
  static const int widths[] = {1, 1, 1, 2, 2, 4, 4, 4, 8};
  if (xt_node_is_buffer(chunk)) {
    size_t length = 0;
    unsigned char *bytes = xt_node_buffer_bytes(chunk, &length);
    int ok = xt_pipeline_append(buffer, bytes, length);
    free(bytes);
    return ok;
  }
  if (xt_is_typed_array(chunk)) {
    int kind = xt_typed_array_kind_of(chunk);
    if (kind < 0 || kind > 8) return 0;
    uint32_t byteLength = xt_typed_array_length(chunk) * (uint32_t)widths[kind];
    unsigned char *bytes = (unsigned char *)malloc(byteLength ? byteLength : 1);
    if (!bytes) return 0;
    if (byteLength > 0) {
      xt_array_buffer_copy_bytes_out(xt_typed_array_backing_buffer(chunk), xt_typed_array_view_offset(chunk), bytes,
                                     byteLength);
    }
    int ok = xt_pipeline_append(buffer, bytes, byteLength);
    free(bytes);
    return ok;
  }
  xt_value text = xt_to_string(chunk);
  const char *data = xt_string_data(text);
  int32_t length = xt_string_length_value(text);
  if (!data) return 1;
  return xt_pipeline_append(buffer, (const unsigned char *)data, length > 0 ? (size_t)length : 0);
}

/* -- source --------------------------------------------------------------- */

static int xt_pipeline_read_file(const char *path, xt_pipeline_buffer *out, xt_value *error) {
  FILE *file = fopen(path, "rb");
  if (!file) {
    char message[512];
    snprintf(message, sizeof(message), "ENOENT: no such file or directory, open '%s'", path);
    *error = xt_pipeline_error("ENOENT", message);
    return 0;
  }
  if (fseek(file, 0, SEEK_END) != 0) {
    fclose(file);
    *error = xt_pipeline_error("EIO", "failed to read the source file");
    return 0;
  }
  long size = ftell(file);
  if (size < 0 || fseek(file, 0, SEEK_SET) != 0) {
    fclose(file);
    *error = xt_pipeline_error("EIO", "failed to read the source file");
    return 0;
  }
  size_t length = (size_t)size;
  unsigned char *bytes = (unsigned char *)malloc(length ? length : 1);
  if (!bytes) {
    fclose(file);
    *error = xt_pipeline_error("ERR_MEMORY", "out of memory");
    return 0;
  }
  size_t read = length > 0 ? fread(bytes, 1, length, file) : 0;
  fclose(file);
  int ok = xt_pipeline_append(out, bytes, read);
  free(bytes);
  if (!ok) *error = xt_pipeline_error("ERR_MEMORY", "out of memory");
  return ok;
}

/* Drain a node-stream source through its `data` events. fs read streams pump on
 * the first `data` listener; a `Readable` built with a `read` hook is driven by
 * calling it until it stops producing. */
static int xt_pipeline_read_stream(xt_value source, xt_pipeline_buffer *out, xt_value *error) {
  xt_value chunks = xt_array_new(0, NULL);
  xt_value state = xt_object_new();
  xt_value collectEnv[1] = {chunks};
  xt_value captureEnv[1] = {state};
  xt_value collect = xt_closure_new((void *)xt_pipeline_collect_chunk, 1, collectEnv);
  xt_value capture = xt_closure_new((void *)xt_pipeline_capture_error, 1, captureEnv);
  /* The error listener must exist before data starts flowing. */
  xt_pipeline_listen(source, "error", capture);
  xt_pipeline_listen(source, "data", collect);

  xt_value read = xt_object_get_cstr(source, "__read");
  if (XT_IS_FUNCTION(read) && !xt_pipeline_finished(source)) {
    for (int guard = 0; guard < 100000; guard++) {
      int32_t before = (int32_t)xt_to_number(xt_array_length(chunks));
      xt_value size = xt_number(65536);
      xt_call_with_this(read, source, 1, &size);
      if (xt_pipeline_finished(source)) break;
      if ((int32_t)xt_to_number(xt_array_length(chunks)) == before) break;
    }
  }

  xt_value captured = xt_object_get_cstr(state, "error");
  if (!xt_truthy(xt_is_nullish(captured))) {
    *error = captured;
    return 0;
  }
  int32_t count = (int32_t)xt_to_number(xt_array_length(chunks));
  for (int32_t i = 0; i < count; i++) {
    if (!xt_pipeline_append_chunk(out, xt_array_get(chunks, xt_number((double)i)))) {
      *error = xt_pipeline_error("ERR_MEMORY", "out of memory");
      return 0;
    }
  }
  return 1;
}

static int xt_pipeline_read_source(xt_value source, xt_pipeline_buffer *out, xt_value *error) {
  int kind = xt_node_stream_kind_value(source);
  if (xt_pipeline_readable(kind)) return xt_pipeline_read_stream(source, out, error);
  const char *path = xt_pipeline_path(source);
  if (path) return xt_pipeline_read_file(path, out, error);
  *error = xt_pipeline_type_error(
      "The \"source\" argument must be a readable stream (pass fs.createReadStream(...) or Readable.from(...))");
  return 0;
}

/* -- destination ---------------------------------------------------------- */

static int xt_pipeline_write_file(const char *path, const unsigned char *data, size_t length, xt_value *error) {
  FILE *file = fopen(path, "wb");
  if (!file) {
    char message[512];
    snprintf(message, sizeof(message), "ENOENT: no such file or directory, open '%s'", path);
    *error = xt_pipeline_error("ENOENT", message);
    return 0;
  }
  size_t written = length > 0 ? fwrite(data, 1, length, file) : 0;
  fclose(file);
  if (written != length) {
    *error = xt_pipeline_error("EIO", "failed to write the destination file");
    return 0;
  }
  return 1;
}

static int xt_pipeline_write_stream(xt_value destination, const unsigned char *data, size_t length, xt_value *error) {
  xt_value state = xt_object_new();
  xt_value captureEnv[1] = {state};
  xt_value capture = xt_closure_new((void *)xt_pipeline_capture_error, 1, captureEnv);
  xt_pipeline_listen(destination, "error", capture);

  xt_value write = xt_object_get_cstr(destination, "write");
  if (!XT_IS_FUNCTION(write)) {
    *error = xt_pipeline_type_error("The \"destination\" argument must be a writable stream");
    return 0;
  }
  xt_value chunk = xt_node_buffer_new(data, (uint32_t)length);
  xt_call_with_this(write, destination, 1, &chunk);
  xt_value end = xt_object_get_cstr(destination, "end");
  if (XT_IS_FUNCTION(end)) xt_call_with_this(end, destination, 0, NULL);

  xt_value captured = xt_object_get_cstr(state, "error");
  if (!xt_truthy(xt_is_nullish(captured))) {
    *error = captured;
    return 0;
  }
  return 1;
}

static int xt_pipeline_write_destination(xt_value destination, const unsigned char *data, size_t length,
                                         xt_value *error) {
  if (xt_pipeline_writable(xt_node_stream_kind_value(destination))) {
    return xt_pipeline_write_stream(destination, data, length, error);
  }
  const char *path = xt_pipeline_path(destination);
  if (path) return xt_pipeline_write_file(path, data, length, error);
  *error = xt_pipeline_type_error(
      "The \"destination\" argument must be a writable stream (pass fs.createWriteStream(...) or a Writable)");
  return 0;
}

/* -- transforms ----------------------------------------------------------- */

/* Run `transform` over `buffer`. User Transform streams receive the whole buffer
 * as one chunk and their emitted chunks are collected; zlib descriptors are
 * applied by the codec. */
static int xt_pipeline_apply_stream_transform(xt_value transform, xt_pipeline_buffer *buffer, xt_value *error) {
  xt_value chunks = xt_array_new(0, NULL);
  xt_value state = xt_object_new();
  xt_value collectEnv[1] = {chunks};
  xt_value captureEnv[1] = {state};
  xt_value collect = xt_closure_new((void *)xt_pipeline_collect_chunk, 1, collectEnv);
  xt_value capture = xt_closure_new((void *)xt_pipeline_capture_error, 1, captureEnv);
  xt_pipeline_listen(transform, "error", capture);
  xt_pipeline_listen(transform, "data", collect);

  xt_value write = xt_object_get_cstr(transform, "write");
  if (!XT_IS_FUNCTION(write)) {
    *error = xt_pipeline_type_error("The transform stream has no write method");
    return 0;
  }
  xt_value chunk = xt_node_buffer_new(buffer->data, (uint32_t)buffer->length);
  xt_call_with_this(write, transform, 1, &chunk);
  xt_value end = xt_object_get_cstr(transform, "end");
  if (XT_IS_FUNCTION(end)) xt_call_with_this(end, transform, 0, NULL);

  xt_value captured = xt_object_get_cstr(state, "error");
  if (!xt_truthy(xt_is_nullish(captured))) {
    *error = captured;
    return 0;
  }
  xt_pipeline_buffer produced = {NULL, 0, 0};
  int32_t count = (int32_t)xt_to_number(xt_array_length(chunks));
  for (int32_t i = 0; i < count; i++) {
    if (!xt_pipeline_append_chunk(&produced, xt_array_get(chunks, xt_number((double)i)))) {
      free(produced.data);
      *error = xt_pipeline_error("ERR_MEMORY", "out of memory");
      return 0;
    }
  }
  free(buffer->data);
  *buffer = produced;
  return 1;
}

static int xt_pipeline_apply_transform(xt_value transform, xt_pipeline_buffer *buffer, xt_value *error) {
  if (!XT_IS_OBJECT(transform)) {
    *error = xt_pipeline_type_error("The \"transforms\" argument must be stream or zlib transform objects");
    return 0;
  }
  if (xt_pipeline_truthy_prop(transform, "__zlib")) {
    unsigned char *out = NULL;
    size_t outLength = 0;
    xt_zlib_status status = xt_zlib_apply_transform(transform, buffer->data, buffer->length, &out, &outLength);
    if (status != XT_ZLIB_OK) {
      free(out);
      *error = xt_pipeline_zlib_error(status);
      return 0;
    }
    free(buffer->data);
    buffer->data = out;
    buffer->length = outLength;
    buffer->capacity = outLength;
    return 1;
  }
  int kind = xt_node_stream_kind_value(transform);
  if (kind == XT_STREAM_PASSTHROUGH) return 1;
  if (kind == XT_STREAM_TRANSFORM || kind == XT_STREAM_DUPLEX) {
    return xt_pipeline_apply_stream_transform(transform, buffer, error);
  }
  *error = xt_pipeline_type_error("The \"transforms\" argument must be stream or zlib transform objects");
  return 0;
}

/* -- pipeline core -------------------------------------------------------- */

int xt_node_stream_run(int32_t argc, xt_value *argv, xt_value *error) {
  *error = XT_UNDEFINED;
  if (argc < 2) {
    *error = xt_pipeline_type_error("The pipeline needs at least a source and a destination stream");
    return 0;
  }
  xt_pipeline_buffer buffer = {NULL, 0, 0};
  if (!xt_pipeline_read_source(argv[0], &buffer, error)) {
    free(buffer.data);
    return 0;
  }
  for (int32_t i = 1; i < argc - 1; i++) {
    if (!xt_pipeline_apply_transform(argv[i], &buffer, error)) {
      free(buffer.data);
      return 0;
    }
  }
  int ok = xt_pipeline_write_destination(argv[argc - 1], buffer.data, buffer.length, error);
  free(buffer.data);
  return ok;
}

xt_value xt_node_stream_pipeline(int32_t argc, xt_value *argv) {
  xt_value error = XT_UNDEFINED;
  if (xt_node_stream_run(argc, argv, &error)) return xt_promise_resolve(xt_undefined());
  return xt_promise_reject(error);
}

/* -- completion (finished) ------------------------------------------------ */

/*
 * Settle once `stream` ends/finishes/closes, or rejects on `error`. The helpers
 * are JS closures because the stream emitter stores listeners as values; the
 * shared `state` object makes the first settlement win.
 */
static xt_value xt_pipeline_settle(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value state = xt_closure_env(env, 0);
  xt_value target = xt_closure_env(env, 1);
  int isError = (int)xt_to_number(xt_closure_env(env, 2));
  if (xt_truthy(xt_object_get_cstr(state, "done"))) return XT_UNDEFINED;
  xt_object_set(state, xt_string_from_cstr("done"), XT_TRUE);
  if (!XT_IS_FUNCTION(target)) return XT_UNDEFINED;
  if (isError) {
    xt_value error = xt_arg(argc, argv, 0);
    xt_closure_call(target, 1, &error);
  } else {
    xt_closure_call(target, 0, NULL);
  }
  return XT_UNDEFINED;
}

static xt_value xt_pipeline_noop(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)env;
  (void)argc;
  (void)argv;
  return XT_UNDEFINED;
}

int xt_node_stream_register_completion(xt_value stream, xt_value onDone, xt_value onError, int drain) {
  xt_value state = xt_object_new();
  xt_value doneEnv[3] = {state, onDone, xt_number(0)};
  xt_value errorEnv[3] = {state, onError, xt_number(1)};
  xt_value done = xt_closure_new((void *)xt_pipeline_settle, 3, doneEnv);
  xt_value failed = xt_closure_new((void *)xt_pipeline_settle, 3, errorEnv);
  xt_pipeline_listen(stream, "end", done);
  xt_pipeline_listen(stream, "finish", done);
  xt_pipeline_listen(stream, "close", done);
  xt_pipeline_listen(stream, "error", failed);
  if (xt_pipeline_finished(stream)) {
    xt_closure_call(done, 0, NULL);
    return 1;
  }
  if (drain) {
    /* Start an fs read stream pumping; other streams just ignore the chunk. */
    xt_value noop = xt_closure_new((void *)xt_pipeline_noop, 0, NULL);
    xt_pipeline_listen(stream, "data", noop);
  }
  return 0;
}

static xt_value xt_pipeline_finished_executor(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value stream = xt_closure_env(env, 0);
  xt_value resolve = xt_arg(argc, argv, 0);
  xt_value reject = xt_arg(argc, argv, 1);
  xt_node_stream_register_completion(stream, resolve, reject, 1);
  return XT_UNDEFINED;
}

xt_value xt_node_stream_finished(int32_t argc, xt_value *argv) {
  xt_value stream = xt_arg(argc, argv, 0);
  xt_value env[1] = {stream};
  xt_value executor = xt_closure_new((void *)xt_pipeline_finished_executor, 1, env);
  xt_value ctorArgs[1] = {executor};
  return xt_promise_ctor(1, ctorArgs);
}
