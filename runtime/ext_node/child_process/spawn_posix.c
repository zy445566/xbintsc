/*
 * POSIX worker half of `child_process.spawn` / `execFile` (see spawn.c).
 *
 * `spawn` forks and `execvp`s the child; stdout/stderr are captured through
 * pipes drained with `poll(2)`. All of this runs on the async I/O pool thread,
 * so the blocking `waitpid`/`poll` never stalls the reactor.
 */

#include "spawn.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>

/* -- argument / environment marshalling (main thread) --------------------- */

/* A NULL-terminated argv copy; `execvp` owns it once the child runs. */
static char **build_argv(const char *command, xt_value args) {
  int32_t count = XT_IS_ARRAY(args) ? xt_array_size(args) : 0;
  xt_value *items = XT_IS_ARRAY(args) ? xt_array_items(args) : NULL;
  char **argv = (char **)malloc(sizeof(char *) * (size_t)(count + 2));
  if (!argv) return NULL;
  argv[0] = spawn_join_string(command);
  if (!argv[0]) {
    free(argv);
    return NULL;
  }
  for (int32_t i = 0; i < count; i++) {
    argv[i + 1] = spawn_join_string(xt_node_cstr(items[i]));
    if (!argv[i + 1]) {
      for (int32_t j = 0; j <= i; j++) free(argv[j]);
      free(argv);
      return NULL;
    }
  }
  argv[count + 1] = NULL;
  return argv;
}

/* A NULL-terminated `envp` for `execvp`, or NULL when the child inherits. */
static char **build_envp(xt_value env) {
  if (!XT_IS_OBJECT(env)) return NULL;
  xt_value keys = xt_object_keys(env);
  int32_t count = XT_IS_ARRAY(keys) ? xt_array_size(keys) : 0;
  xt_value *items = XT_IS_ARRAY(keys) ? xt_array_items(keys) : NULL;
  char **envp = (char **)calloc((size_t)(count + 1), sizeof(char *));
  if (!envp) return NULL;
  int32_t kept = 0;
  for (int32_t i = 0; i < count; i++) {
    xt_value raw = xt_object_get(env, items[i]);
    if (XT_IS_UNDEFINED(raw)) continue;
    const char *name = xt_node_cstr(items[i]);
    const char *value = xt_node_cstr(raw);
    size_t length = strlen(name) + strlen(value) + 2;
    char *entry = (char *)malloc(length);
    if (!entry) continue;
    snprintf(entry, length, "%s=%s", name, value);
    envp[kept++] = entry;
  }
  envp[kept] = NULL;
  return envp;
}

int spawn_build_inputs(spawn_job *job, const char *command, xt_value args, xt_value options) {
  char **argv = build_argv(command, args);
  if (!argv) return 0;
  char **envp = NULL;
  if (XT_IS_OBJECT(options)) {
    xt_value env = xt_object_get_cstr(options, "env");
    envp = build_envp(env);
  }
  job->argv = argv;
  job->envp = envp;
  return 1;
}

/* -- capture (worker thread) ----------------------------------------------- */

static void append_chunk(char **buffer, size_t *length, size_t *capacity, const char *chunk, size_t count) {
  if (*length + count + 1 > *capacity) {
    size_t next = *capacity ? *capacity * 2 : 4096;
    while (next < *length + count + 1) next *= 2;
    char *grown = (char *)realloc(*buffer, next);
    if (!grown) return;
    *buffer = grown;
    *capacity = next;
  }
  memcpy(*buffer + *length, chunk, count);
  *length += count;
  (*buffer)[*length] = 0;
}

/* -- launch (main thread) -------------------------------------------------- */

/* Fork and exec before the job is queued so `spawn()` can return a ChildProcess
 * with its real `pid` synchronously, like Node. The worker half only drains the
 * pipes and waits for that pid. */

static void spawn_job_fail(spawn_job *job, const char *message) {
  job->failed = 1;
  job->failed_message = message;
}

int spawn_job_launch(spawn_job *job) {
  job->out_fd = -1;
  job->err_fd = -1;
  job->pid = 0;
  job->launched = 0;
  /* Writing to a child that already exited must return EPIPE, not terminate
   * the whole process with SIGPIPE (Node installs the same ignore). */
  signal(SIGPIPE, SIG_IGN);

  if (job->stdio_inherit) {
    pid_t pid = fork();
    if (pid < 0) {
      spawn_job_fail(job, "failed to fork");
      return 0;
    }
    if (pid == 0) {
      if (job->detached) setsid();
      if (job->cwd) chdir(job->cwd);
      if (job->envp != NULL) {
        extern char **environ;
        environ = job->envp;
      }
      execvp(job->argv[0], job->argv);
      _exit(127);
    }
    job->pid = (long long)pid;
    job->launched = 1;
    return 1;
  }

  int out_pipe[2] = {-1, -1};
  int err_pipe[2] = {-1, -1};
  int in_pipe[2] = {-1, -1};
  if (!job->stdio_ignore && (pipe(out_pipe) != 0 || pipe(err_pipe) != 0)) {
    if (out_pipe[0] >= 0) {
      close(out_pipe[0]);
      close(out_pipe[1]);
    }
    spawn_job_fail(job, "could not create pipes");
    return 0;
  }
  if (!job->stdio_ignore && job->stdin_mode == 0 && pipe(in_pipe) != 0) {
    close(out_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);
    spawn_job_fail(job, "could not create stdin pipe");
    return 0;
  }

  pid_t pid = fork();
  if (pid < 0) {
    if (!job->stdio_ignore) {
      close(out_pipe[0]);
      close(out_pipe[1]);
      close(err_pipe[0]);
      close(err_pipe[1]);
    }
    if (in_pipe[0] >= 0) {
      close(in_pipe[0]);
      close(in_pipe[1]);
    }
    spawn_job_fail(job, "failed to fork");
    return 0;
  }
  if (pid == 0) {
    if (job->detached) setsid();
    if (job->stdio_ignore) {
      int null_fd = open("/dev/null", O_RDWR);
      if (null_fd >= 0) {
        dup2(null_fd, STDIN_FILENO);
        dup2(null_fd, STDOUT_FILENO);
        dup2(null_fd, STDERR_FILENO);
        if (null_fd > 2) close(null_fd);
      }
    } else {
      if (job->stdin_mode == 0) {
        dup2(in_pipe[0], STDIN_FILENO);
      } else if (job->stdin_mode == 1) {
        int null_fd = open("/dev/null", O_RDONLY);
        if (null_fd >= 0) {
          dup2(null_fd, STDIN_FILENO);
          if (null_fd > 2) close(null_fd);
        }
      }
      if (in_pipe[0] >= 0) {
        close(in_pipe[0]);
        close(in_pipe[1]);
      }
      dup2(out_pipe[1], STDOUT_FILENO);
      dup2(err_pipe[1], STDERR_FILENO);
      close(out_pipe[0]);
      close(out_pipe[1]);
      close(err_pipe[0]);
      close(err_pipe[1]);
    }
    if (job->cwd) chdir(job->cwd);
    if (job->envp != NULL) {
      extern char **environ;
      environ = job->envp;
    }
    execvp(job->argv[0], job->argv);
    _exit(127);
  }

  if (!job->stdio_ignore) {
    close(out_pipe[1]);
    close(err_pipe[1]);
    job->out_fd = out_pipe[0];
    job->err_fd = err_pipe[0];
  }
  if (in_pipe[0] >= 0) {
    close(in_pipe[0]);
    /* Do not leak the write end into later execs of this process. */
    fcntl(in_pipe[1], F_SETFD, FD_CLOEXEC);
    if (job->stdin_pipe != NULL) job->stdin_pipe->fd = in_pipe[1];
  }
  job->pid = (long long)pid;
  job->launched = 1;
  return 1;
}

/* -- capture (worker thread) ----------------------------------------------- */

void spawn_job_run(xt_async_job *base) {
  spawn_job *job = (spawn_job *)base;
  if (!job->launched) return;

  if (job->stdio_inherit || job->stdio_ignore) {
    int status = 0;
    waitpid((pid_t)job->pid, &status, 0);
    job->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    return;
  }

  int fds[2] = {job->out_fd, job->err_fd};
  char *buffers[2] = {NULL, NULL};
  size_t lengths[2] = {0, 0};
  size_t capacities[2] = {0, 0};
  int live = 2;
  while (live > 0) {
    struct pollfd poll_fds[2];
    poll_fds[0].fd = fds[0];
    poll_fds[0].events = POLLIN;
    poll_fds[0].revents = 0;
    poll_fds[1].fd = fds[1];
    poll_fds[1].events = POLLIN;
    poll_fds[1].revents = 0;
    if (poll(poll_fds, 2, -1) < 0) break;
    for (int i = 0; i < 2; i++) {
      if (fds[i] < 0 || !(poll_fds[i].revents & (POLLIN | POLLHUP | POLLERR))) continue;
      char chunk[4096];
      ssize_t got = read(fds[i], chunk, sizeof(chunk));
      if (got > 0) {
        append_chunk(&buffers[i], &lengths[i], &capacities[i], chunk, (size_t)got);
      } else if (got == 0) {
        close(fds[i]);
        fds[i] = -1;
        live--;
      }
    }
  }
  for (int i = 0; i < 2; i++) {
    if (fds[i] >= 0) close(fds[i]);
  }
  job->out_fd = -1;
  job->err_fd = -1;
  job->stdout_data = buffers[0];
  job->stdout_length = lengths[0];
  job->stderr_data = buffers[1];
  job->stderr_length = lengths[1];

  int status = 0;
  waitpid((pid_t)job->pid, &status, 0);
  job->exit_code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* -- stdin pipe (main thread) --------------------------------------------- */

void spawn_stdin_close(spawn_stdin_pipe *pipe) {
  if (!pipe || pipe->closed) return;
  pipe->closed = 1;
  if (pipe->fd >= 0) close(pipe->fd);
  pipe->fd = -1;
}

long long spawn_stdin_write(spawn_stdin_pipe *pipe, const char *data, size_t length) {
  if (!pipe || pipe->closed || pipe->fd < 0) return -1;
  size_t total = 0;
  while (total < length) {
    ssize_t written = write(pipe->fd, data + total, length - total);
    if (written < 0) {
      if (errno == EINTR) continue;
      return total > 0 ? (long long)total : -1;
    }
    if (written == 0) break;
    total += (size_t)written;
  }
  return (long long)total;
}
