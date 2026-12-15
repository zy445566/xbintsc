/* -- read stream ----------------------------------------------------------- */

static void xt_fs_read_stream_pump(xt_value stream);
static void xt_fs_read_stream_finish(xt_value stream);
static void xt_fs_read_stream_fail(xt_value stream, xt_value error);
static void xt_fs_read_stream_settle_pending(xt_value stream, xt_value error);
static xt_value xt_fs_stream_premature_close_error(void);

static int xt_fs_read_stream_encoding(xt_value stream, const char **out) {
  xt_value encoding = xt_node_get(stream, "__encoding");
  *out = XT_IS_STRING(encoding) ? xt_string_data(encoding) : NULL;
  return *out != NULL;
}

static void xt_fs_read_stream_close_fd(xt_value stream) {
  xt_value fdValue = xt_node_get(stream, "__fd");
  if (!XT_IS_NUMBER(fdValue)) return;
  int fd = (int)xt_to_number(fdValue);
  if (fd >= 0 && xt_truthy(xt_node_get(stream, "__autoClose"))) XT_FS_CLOSE(fd);
  if (xt_truthy(xt_node_get(stream, "__autoClose"))) xt_fs_stream_set_number(stream, "__fd", -1);
}

static void xt_fs_read_stream_finish(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__ended"))) return;
  xt_node_set(stream, "__ended", XT_TRUE);
  xt_fs_read_stream_close_fd(stream);
  xt_fs_stream_detach_signal(stream);
  xt_node_emit0(stream, "end");
  xt_node_emit0(stream, "close");
}

static void xt_fs_read_stream_fail(xt_value stream, xt_value error) {
  if (xt_truthy(xt_node_get(stream, "__ended"))) return;
  xt_node_set(stream, "__ended", XT_TRUE);
  xt_node_set(stream, "__failed", XT_TRUE);
  xt_node_set(stream, "__failure", error);
  xt_fs_read_stream_settle_pending(stream, error);
  xt_fs_read_stream_close_fd(stream);
  xt_fs_stream_detach_signal(stream);
  xt_node_emit1(stream, "error", error);
  xt_node_emit0(stream, "close");
}

/* Runs on a worker: read the next chunk and resolve/reject the step promise. */
static void xt_fs_read_stream_complete(xt_fs_stream_job *job) {
  xt_value stream = job->base.roots[1];
  xt_value promise = job->base.roots[0];
  xt_node_set(stream, "__pending", XT_UNDEFINED);
  if (job->err) {
    xt_value error = xt_fs_stream_error_value(job->err, "read");
    xt_fs_read_stream_fail(stream, error);
    xt_promise_reject_value(promise, error);
    return;
  }
  if (job->eof) {
    xt_fs_read_stream_finish(stream);
    xt_promise_fulfill(promise, xt_fs_stream_step(XT_UNDEFINED, 1));
    return;
  }
  long long position = (long long)xt_to_number(xt_node_get(stream, "__pos"));
  if (position >= 0) {
    position += (long long)job->bytes_length;
    xt_fs_stream_set_number(stream, "__pos", (double)position);
  }
  double bytesRead = xt_to_number(xt_node_get(stream, "__bytesRead")) + (double)job->bytes_length;
  xt_fs_stream_set_number(stream, "__bytesRead", bytesRead);
  xt_fs_stream_set_number(stream, "bytesRead", bytesRead);
  const char *encoding = NULL;
  xt_fs_read_stream_encoding(stream, &encoding);
  xt_value chunk = xt_fs_chunk_from_bytes(job->bytes, job->bytes_length, encoding);
  xt_promise_fulfill(promise, xt_fs_stream_step(chunk, 0));
}

static xt_value xt_fs_read_stream_next(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  if (xt_truthy(xt_node_get(thisValue, "__ended"))) {
    return xt_promise_resolve(xt_fs_stream_step(XT_UNDEFINED, 1));
  }
  xt_value pending = xt_node_get(thisValue, "__pending");
  if (xt_is_promise(pending)) return pending;
  if (xt_truthy(xt_node_get(thisValue, "__failed"))) {
    return xt_promise_reject(xt_node_get(thisValue, "__failure"));
  }
  int fd = (int)xt_to_number(xt_node_get(thisValue, "__fd"));
  if (fd < 0) {
    xt_value error = xt_fs_stream_error_value(EBADF, "read");
    xt_fs_read_stream_fail(thisValue, error);
    return xt_promise_reject(error);
  }
  long long chunkSize = (long long)xt_to_number(xt_node_get(thisValue, "__chunk"));
  if (chunkSize <= 0) chunkSize = 65536;
  xt_fs_stream_job *job = xt_fs_stream_job_new(XT_FS_STREAM_JOB_READ);
  job->fd = fd;
  job->position = (long long)xt_to_number(xt_node_get(thisValue, "__pos"));
  job->end = (long long)xt_to_number(xt_node_get(thisValue, "__end"));
  job->length = (size_t)chunkSize;
  xt_value promise = xt_promise_create();
  job->base.roots[0] = promise;
  job->base.roots[1] = thisValue;
  xt_node_set(thisValue, "__pending", promise);
  xt_async_submit(&job->base);
  return promise;
}

static xt_value xt_fs_read_stream_pump_step(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  xt_value stream = xt_closure_env(env, 0);
  xt_node_set(stream, "__pumping", XT_FALSE);
  xt_value step = xt_arg(argc, argv, 0);
  if (!XT_IS_OBJECT(step) || xt_truthy(xt_node_get(step, "done"))) return XT_UNDEFINED;
  xt_node_emit1(stream, "data", xt_node_get(step, "value"));
  xt_fs_read_stream_pump(stream);
  return XT_UNDEFINED;
}

static xt_value xt_fs_read_stream_pump_error(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  xt_value stream = xt_closure_env(env, 0);
  xt_node_set(stream, "__pumping", XT_FALSE);
  xt_value error = xt_arg(argc, argv, 0);
  xt_fs_read_stream_fail(stream, error);
  return XT_UNDEFINED;
}

static void xt_fs_read_stream_pump(xt_value stream) {
  if (xt_truthy(xt_node_get(stream, "__pumping")) || xt_truthy(xt_node_get(stream, "__ended")) ||
      xt_truthy(xt_node_get(stream, "__failed")) || xt_truthy(xt_node_get(stream, "__paused"))) {
    return;
  }
  xt_node_set(stream, "__pumping", XT_TRUE);
  xt_value promise = xt_fs_read_stream_next(stream, XT_UNDEFINED, 0, NULL);
  xt_value environment[1] = {stream};
  xt_value onValue = xt_closure_new((void *)xt_fs_read_stream_pump_step, 1, environment);
  xt_value onError = xt_closure_new((void *)xt_fs_read_stream_pump_error, 1, environment);
  xt_fs_stream_then(promise, onValue, onError);
}

static xt_value xt_fs_read_stream_on(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value base = xt_object_get_cstr(xt_node_stream_proto(), "on");
  xt_value result = xt_call_with_this(base, thisValue, argc, argv);
  const char *event = argc > 0 ? xt_node_cstr(argv[0]) : NULL;
  if (event != NULL && (strcmp(event, "data") == 0 || strcmp(event, "readable") == 0)) {
    xt_fs_read_stream_pump(thisValue);
  }
  return result;
}

static xt_value xt_fs_read_stream_pipe(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value base = xt_object_get_cstr(xt_node_stream_proto(), "pipe");
  xt_value result = xt_call_with_this(base, thisValue, argc, argv);
  xt_fs_read_stream_pump(thisValue);
  return result;
}

static xt_value xt_fs_read_stream_pause(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  xt_node_set(thisValue, "__paused", XT_TRUE);
  return thisValue;
}

static xt_value xt_fs_read_stream_resume(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  xt_node_set(thisValue, "__paused", XT_FALSE);
  xt_fs_read_stream_pump(thisValue);
  return thisValue;
}

static xt_value xt_fs_read_stream_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv);

/* `for await (...) { break; }` closes the stream, like Node's autoDestroy. */
static xt_value xt_fs_read_stream_return(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  return xt_fs_read_stream_destroy(thisValue, env, 0, NULL);
}

static xt_value xt_fs_read_stream_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value error = xt_arg(argc, argv, 0);
  if (!xt_truthy(xt_node_get(thisValue, "__ended"))) {
    xt_node_set(thisValue, "__ended", XT_TRUE);
    xt_value reason = xt_truthy(xt_is_nullish(error)) ? xt_fs_stream_premature_close_error() : error;
    xt_fs_read_stream_settle_pending(thisValue, reason);
    xt_fs_read_stream_close_fd(thisValue);
    xt_fs_stream_detach_signal(thisValue);
    if (!xt_truthy(xt_is_nullish(error))) xt_node_emit1(thisValue, "error", error);
    xt_node_emit0(thisValue, "close");
  }
  return thisValue;
}

static void xt_fs_read_stream_settle_pending(xt_value stream, xt_value error) {
  xt_value pending = xt_node_get(stream, "__pending");
  if (xt_is_promise(pending)) xt_promise_reject_value(pending, error);
  xt_node_set(stream, "__pending", XT_UNDEFINED);
}

static xt_value xt_fs_stream_premature_close_error(void) {
  xt_value message = xt_string_from_cstr("Premature close");
  xt_value error = xt_error_ctor_by_name(xt_string_from_cstr("Error"), 1, &message);
  if (XT_IS_OBJECT(error)) {
    xt_object_set(error, xt_string_from_cstr("code"), xt_string_from_cstr("ERR_STREAM_PREMATURE_CLOSE"));
  }
  return error;
}

static xt_value xt_fs_stream_abort_fire(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value stream = xt_closure_env(env, 0);
  xt_value signal = xt_closure_env(env, 1);
  xt_value reason = xt_fs_abort_reason(signal);
  xt_node_set(stream, "__signalListener", XT_UNDEFINED);
  xt_fs_read_stream_settle_pending(stream, reason);
  xt_fs_read_stream_fail(stream, reason);
  return XT_UNDEFINED;
}

static xt_value xt_fs_read_stream_abort_later(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)argc;
  (void)argv;
  xt_value stream = xt_closure_env(env, 0);
  xt_fs_read_stream_fail(stream, xt_node_get(stream, "__failure"));
  return XT_UNDEFINED;
}

static void xt_fs_read_stream_attach_signal(xt_value stream, xt_value signal) {
  if (!XT_IS_OBJECT(signal)) return;
  xt_node_set(stream, "__signal", signal);
  if (xt_fs_signal_is_aborted(signal)) {
    xt_node_set(stream, "__failure", xt_fs_abort_reason(signal));
    xt_node_set(stream, "__failed", XT_TRUE);
    xt_value environment[1] = {stream};
    xt_value delivery = xt_closure_new((void *)xt_fs_read_stream_abort_later, 1, environment);
    xt_queue_microtask(1, &delivery);
    return;
  }
  xt_value environment[2] = {stream, signal};
  xt_value listener = xt_closure_new((void *)xt_fs_stream_abort_fire, 2, environment);
  xt_node_set(stream, "__signalListener", listener);
  xt_fs_signal_listen(signal, listener);
}

/* `FileHandle.createReadStream([options])`. */
xt_value xt_fh_create_read_stream(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value options = argc > 0 ? argv[0] : XT_UNDEFINED;
  int fd = (int)xt_to_number(xt_node_get(thisValue, "fd"));
  long long start;
  if (xt_fs_stream_has_option(options, "start")) {
    start = xt_fs_stream_option_int(options, "start", 0);
  } else {
    start = fd >= 0 ? (long long)XT_FS_SEEK(fd, 0, SEEK_CUR) : -1;
  }
  xt_value stream = xt_stream_new_readable();
  xt_node_set(stream, "_kind", xt_string_from_cstr("readStream"));
  xt_node_set(stream, "__fd", xt_number((double)fd));
  xt_node_set(stream, "__pos", xt_number((double)start));
  xt_node_set(stream, "__end", xt_number((double)xt_fs_stream_option_int(options, "end", -1)));
  xt_node_set(stream, "__chunk", xt_number((double)xt_fs_stream_option_int(options, "highWaterMark", 65536)));
  xt_node_set(stream, "__autoClose", xt_fs_stream_option_bool(options, "autoClose", 1) ? XT_TRUE : XT_FALSE);
  xt_node_set(stream, "__ended", XT_FALSE);
  xt_node_set(stream, "__pumping", XT_FALSE);
  xt_node_set(stream, "__paused", XT_FALSE);
  xt_node_set(stream, "__failed", XT_FALSE);
  xt_node_set(stream, "__pending", XT_UNDEFINED);
  xt_fs_stream_set_number(stream, "__bytesRead", 0);
  xt_fs_stream_set_number(stream, "bytesRead", 0);
  xt_fs_stream_set_number(stream, "fd", (double)fd);
  const char *encoding = xt_fs_encoding(options);
  if (encoding != NULL) xt_node_set(stream, "__encoding", xt_string_from_cstr(encoding));
  xt_fs_read_stream_attach_signal(stream, xt_fs_option_signal(options));

  xt_node_define_method(stream, "next", (void *)xt_fs_read_stream_next);
  xt_node_define_method(stream, "on", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "addListener", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "once", (void *)xt_fs_read_stream_on);
  xt_node_define_method(stream, "pipe", (void *)xt_fs_read_stream_pipe);
  xt_node_define_method(stream, "pause", (void *)xt_fs_read_stream_pause);
  xt_node_define_method(stream, "resume", (void *)xt_fs_read_stream_resume);
  xt_node_define_method(stream, "destroy", (void *)xt_fs_read_stream_destroy);
  xt_node_define_method(stream, "return", (void *)xt_fs_read_stream_return);
  xt_object_set(stream, xt_symbol_well_known("asyncIterator"), xt_async_iterator_method());
  return stream;
}

/* `FileHandle.readableWebStream([options])`: the same chunks as a WHATWG
 * `ReadableStream`, driven by the read stream's async iterator. */
xt_value xt_fh_readable_web_stream(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  xt_value stream = xt_fh_create_read_stream(thisValue, env, argc, argv);
  xt_value name = xt_string_from_cstr("from");
  return xt_streams_static(name, 1, &stream);
}
