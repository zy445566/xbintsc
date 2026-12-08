/*
 * Node.js `child_process.spawn` / `execFile` / `execSync` for xbintsc.
 *
 * `spawn` and `execFile` launch a child process asynchronously: the capture (or
 * pass-through, for `stdio: "inherit"`) runs on the async I/O pool (the worker
 * half lives in `spawn_win.c` / `spawn_posix.c`), and the completion handler
 * here delivers stdout/stderr chunks and the `close`/`exit`/`error` events on
 * the reactor thread. A ChildProcess is a plain EventEmitter-like object whose
 * `stdout`/`stderr` are Readable streams from the `stream` extension.
 *
 * `execSync` runs through the platform shell (`cmd /c` on Windows, `/bin/sh -c`
 * elsewhere) and delegates to the synchronous `spawnSync` in child_process.c.
 */

#include "spawn.h"

#include <errno.h>
#include <signal.h>

xt_value xt_stream_deliver(xt_value stream, xt_value chunk);
xt_value xt_stream_new_readable(void);
xt_value xt_stream_new_writable(void);
xt_value xt_node_buffer_new(const unsigned char *data, uint32_t length);
xt_value xt_child_process_spawn_sync(int32_t argc, xt_value *argv);
static xt_value xt_child_process_proto(void);
static xt_value xt_child_process_unref(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv);

/* `stdio` may be the Node array form (`["pipe", "pipe", "pipe"]`) or the
 * legacy single string. Only stdin's entry matters here; stdout/stderr keep the
 * capture behaviour below. The default is a pipe, like Node. */
static int xt_spawn_stdin_mode(xt_value options) {
  if (!XT_IS_OBJECT(options)) return 0;
  xt_value stdio = xt_object_get_cstr(options, "stdio");
  xt_value mode = stdio;
  if (XT_IS_ARRAY(stdio)) {
    mode = xt_array_get(stdio, xt_number(0));
  }
  if (!XT_IS_STRING(mode)) return 0;
  const char *name = xt_string_data(mode);
  if (!name) return 0;
  if (strcmp(name, "ignore") == 0) return 1;
  if (strcmp(name, "inherit") == 0) return 2;
  return 0;
}

/* -- job construction (main thread) ---------------------------------------- */

static spawn_job *spawn_job_new(const char *command, xt_value args, xt_value options) {
  spawn_job *job = (spawn_job *)calloc(1, sizeof(spawn_job));
  if (!job) return NULL;
  job->base.run = spawn_job_run;
  job->base.complete = spawn_job_complete;
  job->base.release = spawn_job_release;

  if (XT_IS_OBJECT(options)) {
    xt_value cwd = xt_object_get_cstr(options, "cwd");
    if (XT_IS_STRING(cwd)) job->cwd = spawn_join_string(xt_string_data(cwd));
    xt_value detached = xt_object_get_cstr(options, "detached");
    if (xt_truthy(detached)) job->detached = 1;
    xt_value stdio = xt_object_get_cstr(options, "stdio");
    if (XT_IS_STRING(stdio)) {
      const char *mode = xt_string_data(stdio);
      if (strcmp(mode, "inherit") == 0) job->stdio_inherit = 1;
      else if (strcmp(mode, "ignore") == 0) job->stdio_ignore = 1;
    }
  }

  job->stdin_mode = xt_spawn_stdin_mode(options);
  if (!job->stdio_inherit && !job->stdio_ignore && job->stdin_mode == 0) {
    job->stdin_pipe = (spawn_stdin_pipe *)calloc(1, sizeof(spawn_stdin_pipe));
    if (!job->stdin_pipe) {
      spawn_job_release(&job->base);
      return NULL;
    }
#if defined(_WIN32)
    job->stdin_pipe->handle = NULL;
#else
    job->stdin_pipe->fd = -1;
#endif
  }

  if (!spawn_build_inputs(job, command, args, options)) {
    spawn_job_release(&job->base);
    return NULL;
  }
  return job;
}

/* -- completion (reactor thread) ------------------------------------------ */

void spawn_job_complete(xt_async_job *base) {
  spawn_job *job = (spawn_job *)base;
  if (job->exec_file) {
    xt_value callback = job->base.roots[3];
    if (XT_IS_FUNCTION(callback)) {
      if (job->failed) {
        xt_value error = xt_object_new();
        xt_node_set(error, "message", xt_string_from_cstr(job->failed_message ? job->failed_message : "spawn failed"));
        xt_value args[2] = { error, xt_string_from_cstr("") };
        xt_call_with_this(callback, XT_UNDEFINED, 2, args);
      } else {
        xt_value out = xt_string_new(job->stdout_data ? job->stdout_data : "", job->stdout_length);
        xt_value args[2] = { XT_NULL, out };
        xt_call_with_this(callback, XT_UNDEFINED, 2, args);
      }
    }
    return;
  }

  xt_value child = job->base.roots[0];
  xt_value stdout_stream = job->base.roots[1];
  xt_value stderr_stream = job->base.roots[2];

  if (job->failed) {
    xt_value error = xt_object_new();
    xt_node_set(error, "message", xt_string_from_cstr(job->failed_message ? job->failed_message : "spawn failed"));
    xt_node_emit1(child, "error", error);
    xt_node_emit0(child, "close");
    return;
  }

  if (job->stdio_inherit) {
    xt_node_emit1(child, "exit", xt_number((double)job->exit_code));
    xt_node_emit1(child, "close", xt_number((double)job->exit_code));
    return;
  }
  if (job->stdio_ignore) {
    xt_node_emit1(child, "exit", xt_number((double)job->exit_code));
    xt_node_emit1(child, "close", xt_number((double)job->exit_code));
    return;
  }

  /* Node delivers `Buffer` chunks: consumers such as pi's TextDecoder read
   * `chunk.length` and `chunk[i]` as bytes. A string chunk made every decoded
   * byte NUL (UTF-16 code units are not numbers). */
  xt_value out = xt_node_buffer_new((const unsigned char *)(job->stdout_data ? job->stdout_data : ""),
                                    (uint32_t)job->stdout_length);
  xt_value err = xt_node_buffer_new((const unsigned char *)(job->stderr_data ? job->stderr_data : ""),
                                    (uint32_t)job->stderr_length);
  if (job->stdout_length > 0) xt_stream_deliver(stdout_stream, out);
  if (job->stderr_length > 0) xt_stream_deliver(stderr_stream, err);
  xt_node_emit1(child, "exit", xt_number((double)job->exit_code));
  xt_node_emit1(child, "close", xt_number((double)job->exit_code));
}

void spawn_job_release(xt_async_job *base) {
  spawn_job *job = (spawn_job *)base;
  spawn_stdin_close(job->stdin_pipe);
  free(job->cwd);
#if defined(_WIN32)
  free(job->command_line);
  free(job->env_block);
#else
  if (job->argv != NULL) {
    for (char **entry = job->argv; *entry != NULL; entry++) free(*entry);
    free(job->argv);
  }
  if (job->envp != NULL) {
    for (char **entry = job->envp; *entry != NULL; entry++) free(*entry);
    free(job->envp);
  }
#endif
  free(job->stdout_data);
  free(job->stderr_data);
  free(job);
}

/* -- ChildProcess construction (main thread) ------------------------------ */

static spawn_stdin_pipe *xt_child_stdin_pipe_of(xt_value stream) {
  xt_value raw = xt_node_get(stream, "__xt_stdin_pipe");
  if (!XT_IS_NUMBER(raw)) return NULL;
  return (spawn_stdin_pipe *)(uintptr_t)xt_to_number(raw);
}

static xt_value xt_child_stdin_noop(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)thisValue;
  (void)env;
  (void)argc;
  (void)argv;
  return XT_UNDEFINED;
}

static xt_value xt_child_stdin_write(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  spawn_stdin_pipe *pipe = xt_child_stdin_pipe_of(thisValue);
  if (!pipe || pipe->closed || argc < 1) return XT_FALSE;
  xt_string *text = xt_as_string(xt_to_string(argv[0]));
  if (!text) return XT_FALSE;
  if (spawn_stdin_write(pipe, xt_string_bytes(text), text->length) < 0) {
    xt_value error = xt_object_new();
    xt_node_set(error, "message", xt_string_from_cstr("Error: write EPIPE"));
    xt_node_emit1(thisValue, "error", error);
    return XT_FALSE;
  }
  return XT_TRUE;
}

static xt_value xt_child_stdin_end(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value chunk = xt_arg_at(argc, argv, 0);
  if (!xt_truthy(xt_is_nullish(chunk))) {
    xt_value writeFn = xt_object_get_cstr(thisValue, "write");
    if (XT_IS_FUNCTION(writeFn)) {
      xt_value noop = xt_closure_new((void *)xt_child_stdin_noop, 0, NULL);
      xt_value args[3] = {chunk, XT_UNDEFINED, noop};
      xt_call_with_this(writeFn, thisValue, 3, args);
    }
  }
  spawn_stdin_close(xt_child_stdin_pipe_of(thisValue));
  xt_node_set(thisValue, "__writeEnded", XT_TRUE);
  xt_node_emit0(thisValue, "finish");
  for (int32_t i = 0; i < argc; i++) {
    if (XT_IS_FUNCTION(argv[i])) {
      xt_call_with_this(argv[i], XT_UNDEFINED, 0, NULL);
      break;
    }
  }
  return thisValue;
}

static xt_value xt_child_stdin_destroy(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  spawn_stdin_close(xt_child_stdin_pipe_of(thisValue));
  xt_node_set(thisValue, "__destroyed", XT_TRUE);
  xt_node_emit0(thisValue, "close");
  return thisValue;
}

/* A writable `child.stdin` whose writes go to the OS pipe. The pipe pointer is
 * carried as a number: user-space addresses fit in 53 bits on every supported
 * target, and the stream outlives the job so a late write can still read the
 * shared `closed` flag. */
static xt_value xt_child_stdin_stream(spawn_stdin_pipe *pipe) {
  if (!pipe) return XT_NULL;
  xt_value stream = xt_stream_new_writable();
  xt_node_set(stream, "__xt_stdin_pipe", xt_number((double)(uintptr_t)pipe));
  xt_node_set(stream, "__write", xt_closure_new((void *)xt_child_stdin_write, 0, NULL));
  xt_node_define_method(stream, "end", (void *)xt_child_stdin_end);
  xt_node_define_method(stream, "destroy", (void *)xt_child_stdin_destroy);
  return stream;
}

static xt_value xt_child_process_new(xt_value stdout_stream, xt_value stderr_stream, xt_value stdin_stream) {
  xt_value child = xt_object_new_with_proto(xt_child_process_proto());
  xt_node_set(child, "stdout", stdout_stream);
  xt_node_set(child, "stderr", stderr_stream);
  xt_node_set(child, "stdin", stdin_stream);
  return child;
}

xt_value xt_child_process_spawn(int32_t argc, xt_value *argv) {
  const char *command = argc > 0 ? xt_node_cstr(argv[0]) : "";
  xt_value args = argc > 1 ? argv[1] : XT_UNDEFINED;
  xt_value options = argc > 2 ? argv[2] : XT_UNDEFINED;

  spawn_job *job = spawn_job_new(command, args, options);
  if (!job) return XT_UNDEFINED;

  /* Launch before returning so the ChildProcess carries its real pid, which
   * pi uses to track and kill timed-out/aborted process trees. */
  spawn_job_launch(job);

  xt_value stdout_stream = xt_stream_new_readable();
  xt_value stderr_stream = xt_stream_new_readable();
  xt_value stdin_stream = xt_child_stdin_stream(job->stdin_pipe);
  xt_value child = xt_child_process_new(stdout_stream, stderr_stream, stdin_stream);
  if (job->pid > 0) xt_node_set(child, "pid", xt_number((double)job->pid));
  job->base.roots[0] = child;
  job->base.roots[1] = stdout_stream;
  job->base.roots[2] = stderr_stream;

  xt_async_submit(&job->base);
  return child;
}

/* `execFile(file, args, options, callback)`: async, no shell, callback gets
 * (error, stdout). Reuses the spawn capture with the callback as a root. */
xt_value xt_child_process_exec_file(int32_t argc, xt_value *argv) {
  const char *file = argc > 0 ? xt_node_cstr(argv[0]) : "";
  xt_value args = argc > 1 ? argv[1] : XT_UNDEFINED;
  xt_value options = argc > 2 ? argv[2] : XT_UNDEFINED;
  xt_value callback = argc > 3 ? argv[3] : XT_UNDEFINED;

  spawn_job *job = spawn_job_new(file, args, options);
  if (!job) return XT_UNDEFINED;
  spawn_job_launch(job);
  job->exec_file = 1;
  job->base.roots[3] = callback;
  xt_async_submit(&job->base);
  return XT_UNDEFINED;
}

/* `execSync(command, options)`: synchronous, runs through the platform shell and
 * returns the captured stdout string. */
xt_value xt_child_process_exec_sync(int32_t argc, xt_value *argv) {
  const char *command = argc > 0 ? xt_node_cstr(argv[0]) : "";
  xt_value options = argc > 1 ? argv[1] : XT_UNDEFINED;
#if defined(_WIN32)
  const char *shell = "cmd";
  xt_value shell_args[2] = { xt_string_from_cstr("/c"), xt_string_from_cstr(command) };
#else
  const char *shell = "/bin/sh";
  xt_value shell_args[2] = { xt_string_from_cstr("-c"), xt_string_from_cstr(command) };
#endif
  xt_value args_array = xt_array_new(2, shell_args);
  xt_value spawn_argv[3] = { xt_string_from_cstr(shell), args_array, options };
  xt_value result = xt_child_process_spawn_sync(3, spawn_argv);
  return xt_object_get_cstr(result, "stdout");
}

/* -- ChildProcess prototype ------------------------------------------------ */

/* `child.kill([signal])`: `true` when the signal was delivered, `false` when
 * the child is already gone — Node's answer for a destroyed handle — and a
 * Node-shaped error for anything else. It shares `process.kill`'s signal
 * resolution and platform kill, so both accept the same names and report the
 * same errno. A child whose launch failed never got a pid, so it answers
 * `false` (there is nothing to signal). */
static xt_value xt_child_process_kill(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  xt_value pid = xt_node_get(thisValue, "pid");
  if (!XT_IS_NUMBER(pid)) return xt_bool(0);
  xt_value signal = argc > 0 ? argv[0] : XT_UNDEFINED;
  int signal_number = xt_is_nullish(signal) ? SIGTERM : xt_process_signal_number(signal);
  if (signal_number < 0) {
    xt_throw(xt_error_from_message("Error: Unknown signal"));
    return XT_UNDEFINED;
  }
  int failure = xt_process_send_signal((int)xt_to_number(pid), signal_number);
  if (failure == ESRCH) return xt_bool(0);
  if (failure != 0) {
    xt_throw(xt_process_kill_error(failure));
    return XT_UNDEFINED;
  }
  return xt_bool(1);
}

static xt_value xt_child_process_proto(void) {
  static xt_value proto = 0;
  xt_gc_add_root(&proto);
  if (proto) return proto;
  proto = xt_object_new();
  xt_node_install_emitter(proto);
  xt_node_define_method(proto, "kill", (void *)xt_child_process_kill);
  xt_node_define_method(proto, "unref", (void *)xt_child_process_unref);
  xt_node_define_method(proto, "ref", (void *)xt_child_process_unref);
  return proto;
}

/* `child.unref()` / `child.ref()`: accepted so libraries that detach a
 * fire-and-forget child (opening a browser) do not throw. The async job still
 * waits for the child; only the object-level call is a no-op. */
static xt_value xt_child_process_unref(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  return thisValue;
}
