/* -- write stream ---------------------------------------------------------- */

static void xt_fs_write_stream_start_next(xt_value stream);
static void xt_fs_write_stream_fail(xt_value stream, xt_value error);
static void xt_fs_write_stream_finish(xt_value stream);

static xt_value xt_fs_write_stream_queue(xt_value stream) {
  xt_value queue = xt_node_get(stream, "__queue");
  if (!XT_IS_ARRAY(queue)) {
    queue = xt_array_new(0, NULL);
    xt_node_set(stream, "__queue", queue);
  }
  return queue;
}

static void xt_fs_write_stream_close_fd(xt_value stream) {
  int fd = (int)xt_to_number(xt_node_get(stream, "__fd"));
  if (fd >= 0 && xt_truthy(xt_node_get(stream, "__autoClose"))) XT_FS_CLOSE(fd);
  if (xt_truthy(xt_node_get(stream, "__autoClose"))) xt_fs_stream_set_number(stream, "__fd", -1);
}

static void xt_fs_write_stream_finalize(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__finalized"))) return;
  xt_node_set(stream, "__finalized", XT_TRUE);
  xt_fs_write_stream_close_fd(stream);
  xt_fs_stream_detach_signal(stream);
  xt_node_set(stream, "writable", XT_FALSE);
  xt_node_set(stream, "destroyed", XT_TRUE);
  xt_node_emit0(stream, "finish");
  xt_node_emit0(stream, "close");
  xt_fs_stream_call(xt_node_get(stream, "__endCallback"), 0, NULL);
  xt_node_set(stream, "__endCallback", XT_UNDEFINED);
}

static void xt_fs_write_stream_sync_complete(xt_fs_stream_job *job) {
  xt_value stream = job->base.roots[0];
  if (job->err) {
    xt_fs_write_stream_fail(stream, xt_fs_stream_error_value(job->err, "fsync"));
    return;
  }
  xt_fs_write_stream_finalize(stream);
}

static void xt_fs_write_stream_finish(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__finalized")) || xt_truthy(xt_node_get(stream, "__finishing")) ||
      xt_truthy(xt_node_get(stream, "__failed")) || xt_truthy(xt_node_get(stream, "__destroyed"))) {
    return;
  }
  xt_node_set(stream, "__finishing", XT_TRUE);
  int fd = (int)xt_to_number(xt_node_get(stream, "__fd"));
  if (xt_truthy(xt_node_get(stream, "__flush")) && fd >= 0) {
    xt_fs_stream_job *job = xt_fs_stream_job_new(XT_FS_STREAM_JOB_SYNC);
    job->fd = fd;
    job->base.roots[0] = stream;
    xt_async_submit(&job->base);
    return;
  }
  xt_fs_write_stream_finalize(stream);
}

static void xt_fs_write_stream_shift(xt_value stream, xt_value *outEntry) {
  xt_value queue = xt_fs_write_stream_queue(stream);
  int32_t count = (int32_t)xt_to_number(xt_array_length(queue));
  if (count == 0) {
    *outEntry = XT_UNDEFINED;
    return;
  }
  *outEntry = xt_array_get(queue, xt_number(0));
  xt_value rest = xt_array_new(0, NULL);
  for (int32_t i = 1; i < count; i++) xt_array_push(rest, xt_array_get(queue, xt_number((double)i)));
  xt_node_set(stream, "__queue", rest);
}

static void xt_fs_write_stream_start_next(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__failed")) || xt_truthy(xt_node_get(stream, "__destroyed"))) return;
  int fd = (int)xt_to_number(xt_node_get(stream, "__fd"));
  if (fd < 0) {
    xt_fs_write_stream_fail(stream, xt_fs_stream_error_value(EBADF, "write"));
    return;
  }
  xt_value entry = XT_UNDEFINED;
  xt_fs_write_stream_shift(stream, &entry);
  if (!XT_IS_OBJECT(entry)) {
    xt_node_set(stream, "__writing", XT_FALSE);
    if (xt_truthy(xt_node_get(stream, "__needDrain"))) {
      xt_node_set(stream, "__needDrain", XT_FALSE);
      xt_node_set(stream, "writableNeedDrain", XT_FALSE);
      /* Node does not emit `drain` once `end()` has been called; `finish`
       * follows instead. */
      if (!xt_truthy(xt_node_get(stream, "__ending"))) xt_node_emit0(stream, "drain");
    }
    if (xt_truthy(xt_node_get(stream, "__ending"))) xt_fs_write_stream_finish(stream);
    return;
  }
  size_t length = 0;
  unsigned char *bytes = xt_node_buffer_bytes(xt_node_get(entry, "data"), &length);
  xt_fs_stream_job *job = xt_fs_stream_job_new(XT_FS_STREAM_JOB_WRITE);
  job->fd = fd;
  job->position = (long long)xt_to_number(xt_node_get(stream, "__pos"));
  job->data = bytes;
  job->data_length = length;
  job->base.roots[0] = stream;
  job->base.roots[1] = xt_node_get(entry, "callback");
  xt_node_set(stream, "__writing", XT_TRUE);
  xt_async_submit(&job->base);
}

static void xt_fs_write_stream_complete(xt_fs_stream_job *job) {
  xt_value stream = job->base.roots[0];
  xt_value callback = job->base.roots[1];
  if (job->err) {
    xt_value error = xt_fs_stream_error_value(job->err, "write");
    xt_fs_stream_call(callback, 1, &error);
    xt_fs_write_stream_fail(stream, error);
    return;
  }
  long long position = (long long)xt_to_number(xt_node_get(stream, "__pos"));
  if (position >= 0) xt_fs_stream_set_number(stream, "__pos", (double)(position + job->written));
  double bytesWritten = xt_to_number(xt_node_get(stream, "bytesWritten")) + (double)job->written;
  xt_fs_stream_set_number(stream, "bytesWritten", bytesWritten);
  double pending = xt_to_number(xt_node_get(stream, "__pendingBytes")) - (double)job->data_length;
  if (pending < 0) pending = 0;
  xt_fs_stream_set_number(stream, "__pendingBytes", pending);
  xt_fs_stream_set_number(stream, "writableLength", pending);
  xt_value noError = xt_null();
  xt_fs_stream_call(callback, 1, &noError);
  xt_fs_write_stream_start_next(stream);
}

static int xt_fs_write_stream_status_error(xt_value error) { return !xt_truthy(xt_is_nullish(error)); }

static void xt_fs_write_stream_fail(xt_value stream, xt_value error) {
  if (xt_truthy(xt_node_get(stream, "__failed")) || xt_truthy(xt_node_get(stream, "__finalized"))) return;
  xt_node_set(stream, "__failed", XT_TRUE);
  xt_node_set(stream, "__failure", error);
  xt_node_set(stream, "__writing", XT_FALSE);
  xt_fs_write_stream_close_fd(stream);
  xt_fs_stream_detach_signal(stream);
  xt_value queue = xt_fs_write_stream_queue(stream);
  int32_t count = (int32_t)xt_to_number(xt_array_length(queue));
  for (int32_t i = 0; i < count; i++) {
    xt_value entry = xt_array_get(queue, xt_number((double)i));
    xt_value callback = xt_object_get_cstr(entry, "callback");
    xt_fs_stream_call(callback, 1, &error);
  }
  xt_node_set(stream, "__queue", xt_array_new(0, NULL));
  xt_node_set(stream, "writable", XT_FALSE);
  xt_node_set(stream, "destroyed", XT_TRUE);
  xt_fs_stream_call(xt_node_get(stream, "__endCallback"), 1, &error);
  xt_node_set(stream, "__endCallback", XT_UNDEFINED);
  xt_node_emit1(stream, "error", error);
  xt_node_emit0(stream, "close");
}

static xt_value xt_fs_write_stream_write(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value chunk = xt_arg(argc, argv, 0);
  xt_value encoding = xt_arg(argc, argv, 1);
  xt_value callback = xt_arg(argc, argv, 2);
  if (XT_IS_FUNCTION(encoding)) {
    callback = encoding;
    encoding = XT_UNDEFINED;
  }
  if (xt_truthy(xt_is_nullish(chunk)) || xt_truthy(xt_node_get(thisValue, "__failed")) ||
      xt_truthy(xt_node_get(thisValue, "__destroyed")) || xt_truthy(xt_node_get(thisValue, "__finalized"))) {
    if (XT_IS_FUNCTION(callback)) {
      xt_value error = xt_truthy(xt_node_get(thisValue, "__failed")) &&
                               !xt_truthy(xt_is_nullish(xt_node_get(thisValue, "__failure")))
                           ? xt_node_get(thisValue, "__failure")
                           : xt_fs_stream_error_value(EINVAL, "write");
      xt_fs_stream_call(callback, 1, &error);
    }
    return XT_FALSE;
  }
  size_t length = 0;
  unsigned char *bytes = NULL;
  if (xt_node_is_buffer(chunk)) {
    bytes = xt_node_buffer_bytes(chunk, &length);
  } else {
    xt_value text = xt_to_string(chunk);
    const char *data = xt_string_data(text);
    int32_t textLength = xt_string_length_value(text);
    const char *charset = xt_fs_encoding(encoding);
    if (data != NULL && textLength >= 0) bytes = xt_fs_decode_text(data, (size_t)textLength, charset, &length);
  }
  if (bytes == NULL) return XT_FALSE;
  xt_value stored = xt_node_buffer_new(bytes, (uint32_t)length);
  free(bytes);
  xt_value entry = xt_object_new();
  xt_node_set(entry, "data", stored);
  xt_node_set(entry, "callback", XT_IS_FUNCTION(callback) ? callback : XT_UNDEFINED);
  xt_array_push(xt_fs_write_stream_queue(thisValue), entry);
  double pending = xt_to_number(xt_node_get(thisValue, "__pendingBytes")) + (double)length;
  xt_fs_stream_set_number(thisValue, "__pendingBytes", pending);
  xt_fs_stream_set_number(thisValue, "writableLength", pending);
  if (!xt_truthy(xt_node_get(thisValue, "__writing"))) xt_fs_write_stream_start_next(thisValue);
  long long highWaterMark = (long long)xt_to_number(xt_node_get(thisValue, "__chunk"));
  int writable = pending < (double)highWaterMark;
  if (!writable) {
    xt_node_set(thisValue, "__needDrain", XT_TRUE);
    xt_node_set(thisValue, "writableNeedDrain", XT_TRUE);
  }
  return writable ? XT_TRUE : XT_FALSE;
}

static xt_value xt_fs_write_stream_end(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value callback = XT_UNDEFINED;
  int32_t first = argc;
  for (int32_t i = 0; i < argc; i++) {
    if (XT_IS_FUNCTION(argv[i])) {
      callback = argv[i];
      if (i < first) first = i;
    }
  }
  if (first > 0) {
    xt_value chunk = argv[0];
    if (!xt_truthy(xt_is_nullish(chunk))) {
      xt_value writeArgs[1] = {chunk};
      xt_fs_write_stream_write(thisValue, XT_UNDEFINED, 1, writeArgs);
    }
  }
  xt_node_set(thisValue, "__ending", XT_TRUE);
  xt_node_set(thisValue, "__endCallback", callback);
  if (!xt_truthy(xt_node_get(thisValue, "__writing"))) xt_fs_write_stream_finish(thisValue);
  return thisValue;
}

static xt_value xt_fs_write_stream_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value error = xt_arg(argc, argv, 0);
  if (!xt_truthy(xt_node_get(thisValue, "__finalized"))) {
    xt_node_set(thisValue, "__destroyed", XT_TRUE);
    if (xt_fs_write_stream_status_error(error)) {
      xt_fs_write_stream_fail(thisValue, error);
    } else {
      xt_node_set(thisValue, "__finalized", XT_TRUE);
      xt_fs_write_stream_close_fd(thisValue);
      xt_fs_stream_detach_signal(thisValue);
      xt_node_set(thisValue, "writable", XT_FALSE);
      xt_node_emit0(thisValue, "close");
    }
  }
  return thisValue;
}

/* The write-side abort listener: destroying the stream reports the AbortError
 * through the usual `error` event (and to any pending write callbacks). */
static xt_value xt_fs_write_stream_abort_fire(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value stream = xt_closure_env(env, 0);
  xt_value signal = xt_closure_env(env, 1);
  xt_node_set(stream, "__signalListener", XT_UNDEFINED);
  xt_fs_write_stream_fail(stream, xt_fs_abort_reason(signal));
  return XT_UNDEFINED;
}

static xt_value xt_fs_write_stream_abort_later(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value stream = xt_closure_env(env, 0);
  xt_fs_write_stream_fail(stream, xt_node_get(stream, "__failure"));
  return XT_UNDEFINED;
}

static void xt_fs_write_stream_attach_signal(xt_value stream, xt_value signal) {
  if (!XT_IS_OBJECT(signal)) return;
  xt_node_set(stream, "__signal", signal);
  if (xt_fs_signal_is_aborted(signal)) {
    xt_node_set(stream, "__failure", xt_fs_abort_reason(signal));
    xt_node_set(stream, "__failed", XT_TRUE);
    xt_value environment[1] = {stream};
    xt_value delivery = xt_closure_new((void *)xt_fs_write_stream_abort_later, 1, environment);
    xt_queue_microtask(1, &delivery);
    return;
  }
  xt_value environment[2] = {stream, signal};
  xt_value listener = xt_closure_new((void *)xt_fs_write_stream_abort_fire, 2, environment);
  xt_node_set(stream, "__signalListener", listener);
  xt_fs_signal_listen(signal, listener);
}

/* `FileHandle.createWriteStream([options])`. */
xt_value xt_fh_create_write_stream(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value options = argc > 0 ? argv[0] : XT_UNDEFINED;
  int fd = (int)xt_to_number(xt_node_get(thisValue, "fd"));
  xt_value stream = xt_stream_new_writable();
  xt_node_set(stream, "_kind", xt_string_from_cstr("writeStream"));
  xt_node_set(stream, "__fd", xt_number((double)fd));
  xt_node_set(stream, "__pos", xt_number((double)(xt_fs_stream_has_option(options, "start")
                                                      ? xt_fs_stream_option_int(options, "start", 0)
                                                      : -1)));
  xt_node_set(stream, "__autoClose", xt_fs_stream_option_bool(options, "autoClose", 1) ? XT_TRUE : XT_FALSE);
  xt_node_set(stream, "__flush", xt_fs_stream_option_bool(options, "flush", 0) ? XT_TRUE : XT_FALSE);
  long long highWaterMark = xt_fs_stream_option_int(options, "highWaterMark", 16384);
  if (highWaterMark <= 0) highWaterMark = 16384;
  xt_node_set(stream, "__chunk", xt_number((double)highWaterMark));
  xt_node_set(stream, "__queue", xt_array_new(0, NULL));
  xt_node_set(stream, "__writing", XT_FALSE);
  xt_node_set(stream, "__needDrain", XT_FALSE);
  xt_node_set(stream, "__ending", XT_FALSE);
  xt_node_set(stream, "__finishing", XT_FALSE);
  xt_node_set(stream, "__finalized", XT_FALSE);
  xt_node_set(stream, "__failed", XT_FALSE);
  xt_node_set(stream, "__destroyed", XT_FALSE);
  xt_node_set(stream, "writable", XT_TRUE);
  xt_node_set(stream, "destroyed", XT_FALSE);
  xt_node_set(stream, "writableHighWaterMark", xt_number((double)highWaterMark));
  xt_node_set(stream, "writableNeedDrain", XT_FALSE);
  xt_fs_stream_set_number(stream, "__pendingBytes", 0);
  xt_fs_stream_set_number(stream, "writableLength", 0);
  xt_fs_stream_set_number(stream, "bytesWritten", 0);
  xt_fs_stream_set_number(stream, "fd", (double)fd);
  xt_fs_write_stream_attach_signal(stream, xt_fs_option_signal(options));

  xt_node_define_method(stream, "write", (void *)xt_fs_write_stream_write);
  xt_node_define_method(stream, "end", (void *)xt_fs_write_stream_end);
  xt_node_define_method(stream, "destroy", (void *)xt_fs_write_stream_destroy);
  return stream;
}
