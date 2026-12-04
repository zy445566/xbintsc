/*
 * Shared job model for the asynchronous `child_process.spawn` / `execFile`
 * implementation.
 *
 * The worker half (`spawn_win.c` / `spawn_posix.c`) launches the child and
 * captures stdout/stderr on the async I/O pool; the main-thread half
 * (`spawn.c`) turns those results into `xt_value`s, emits the stream/`exit`/
 * `close` events and frees the job. Exactly one platform file is compiled per
 * host, selected by the extension's `runtimeSources()`.
 */
#ifndef XT_NODE_CHILD_PROCESS_SPAWN_H
#define XT_NODE_CHILD_PROCESS_SPAWN_H

#include "../node_common.h"

/* The parent's end of a child's stdin pipe. The job and the ChildProcess's
 * stdin stream share one instance: either side may close it, and the `closed`
 * flag keeps a second close from hitting a recycled OS handle. Instances are
 * intentionally never freed (a few bytes per spawn) so a late write from the
 * stream can still read the flag safely. */
typedef struct {
#if defined(_WIN32)
  void *handle; /* HANDLE */
#else
  int fd;
#endif
  int closed;
} spawn_stdin_pipe;

typedef struct spawn_job {
  xt_async_job base; /* must stay first */
  char *cwd;
  int stdio_inherit;
  int stdio_ignore;
  int detached;
  int exec_file;
  int exit_code;
  int failed;
  char *failed_message;
  char *stdout_data;
  size_t stdout_length;
  char *stderr_data;
  size_t stderr_length;
  /* stdin wiring: 0 = pipe (the default), 1 = ignore (NUL), 2 = inherit. */
  int stdin_mode;
  spawn_stdin_pipe *stdin_pipe;
  /* `spawn_job_launch` runs on the main thread so the returned ChildProcess
   * can carry the real pid; the worker only captures output and waits. */
  long long pid;
  int launched;
#if defined(_WIN32)
  char *command_line;
  char *env_block;
  void *process_handle; /* HANDLE */
  void *out_read;       /* HANDLE */
  void *err_read;       /* HANDLE */
#else
  char **argv;
  char **envp;
  int out_fd;
  int err_fd;
#endif
} spawn_job;

/* Copy a NUL-terminated string; NULL stays NULL. */
static inline char *spawn_join_string(const char *text) {
  if (!text) return NULL;
  size_t length = strlen(text);
  char *copy = (char *)malloc(length + 1);
  if (!copy) return NULL;
  memcpy(copy, text, length + 1);
  return copy;
}

/* Shared orchestration (spawn.c). */
void spawn_job_complete(xt_async_job *base);
void spawn_job_release(xt_async_job *base);

/* Platform stdin pipe helpers (spawn_win.c / spawn_posix.c). `write` returns
 * the number of bytes written, or -1 once the pipe is closed. */
void spawn_stdin_close(spawn_stdin_pipe *pipe);
long long spawn_stdin_write(spawn_stdin_pipe *pipe, const char *data, size_t length);

/* Platform launch (main thread), worker capture, and input marshalling
 * (spawn_win.c / spawn_posix.c). */
int spawn_job_launch(spawn_job *job);
void spawn_job_run(xt_async_job *base);
int spawn_build_inputs(spawn_job *job, const char *command, xt_value args, xt_value options);

#endif /* XT_NODE_CHILD_PROCESS_SPAWN_H */
