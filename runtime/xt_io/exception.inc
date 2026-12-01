/* ------------------------------------------------------------------------- */
/* Exceptions                                                                */
/* ------------------------------------------------------------------------- */

/*
 * `try`/`catch` is implemented with a stack of setjmp frames. The compiler
 * allocates a frame with `xt_try_enter`, calls `_setjmp` on it, and pops it
 * with `xt_try_leave`. `xt_throw` longjmps into the innermost frame when one
 * is active, and only prints + exits when the exception is uncaught.
 */
static xt_try_frame *g_try_top = NULL;

/* Program arguments, captured once by `xt_set_program_args` from `main`. */
int32_t xt_program_argc = 0;
char **xt_program_argv = NULL;

/* ------------------------------------------------------------------------- */
/* Shadow call stack                                                         */
/* ------------------------------------------------------------------------- */

/*
 * Compiled functions push one frame on entry and pop it before returning, so
 * `Error` can capture a JavaScript-level stack without any debug metadata.
 * Generator bodies are not tracked (they switch stacks and can be suspended
 * indefinitely); a normal function called from a generator is tracked normally.
 *
 * `name`/`file` point into the module's static string constants; the runtime
 * never frees them. The depth is trimmed when a `try` frame is left, so frames
 * from calls unwound by a throw cannot leak into a later stack.
 */
#define XT_STACK_MAX_DEPTH 256

typedef struct {
  const char *name;
  const char *file;
  int32_t line;
} xt_stack_entry;

static xt_stack_entry g_stack[XT_STACK_MAX_DEPTH];
static int32_t g_stack_depth = 0;
/* Bumped on every push/pop so the hang watchdog (`watchdog.inc`) can tell a
 * program that is working from one that is spinning without calling anything. */
static volatile unsigned long long g_stack_ticks = 0;

/* The module whose top-level code is running. Every module of a bundle shares
 * one generated function, so a crash inside a module body would otherwise be
 * reported at the entry file's offsets. Codegen emits one call per module
 * boundary. */
static const char *g_current_module = NULL;

/* Defined in `watchdog.inc`, which is included after this file. */
static void xt_stack_watchdog_start_once(void);

/** Print the shadow stack, innermost frame first (used by the hang watchdog
 * and by hosts that want the JavaScript frames on a fatal signal). */
static void xt_stack_dump_frames(void) {
  int32_t depth = g_stack_depth;
  if (depth < 0) depth = 0;
  if (depth > XT_STACK_MAX_DEPTH) depth = XT_STACK_MAX_DEPTH;
  for (int32_t index = depth - 1; index >= 0; index--) {
    const xt_stack_entry *entry = &g_stack[index];
    fprintf(stderr, "    at %s (%s:%d)\n",
            entry->name && entry->name[0] ? entry->name : "anonymous",
            entry->file && entry->file[0] ? entry->file : "<anonymous>", entry->line);
  }
  if (depth == 0 && g_current_module != NULL) {
    fprintf(stderr, "    (no JavaScript frame; module %s)\n", g_current_module);
  }
}

void xt_stack_push(const char *name, const char *file, int32_t line) {
  g_stack_ticks++;
  xt_stack_watchdog_start_once();
  if (g_stack_depth >= XT_STACK_MAX_DEPTH) return;
  xt_stack_entry *entry = &g_stack[g_stack_depth++];
  entry->name = name;
  entry->file = file;
  entry->line = line;
}

void xt_stack_pop(void) {
  g_stack_ticks++;
  if (g_stack_depth > 0) g_stack_depth--;
}

int32_t xt_stack_depth(void) { return g_stack_depth; }

void xt_stack_set_line(int32_t line) {
  /* Called just before an `Error` is constructed, so the innermost frame
   * reports the construction line rather than the function's declaration. */
  if (g_stack_depth > 0) g_stack[g_stack_depth - 1].line = line;
}

void xt_stack_trim(int32_t depth) {
  if (depth < 0) depth = 0;
  if (depth < g_stack_depth) g_stack_depth = depth;
}

void xt_stack_set_module(const char *name) { g_current_module = name; }


static void xt_stack_append(char **buffer, size_t *length, size_t *capacity, const char *text) {
  size_t count = strlen(text);
  if (*length + count + 1 > *capacity) {
    size_t next = *capacity ? *capacity : 256;
    while (next < *length + count + 1) next *= 2;
    char *grown = (char *)realloc(*buffer, next);
    if (!grown) return;
    *buffer = grown;
    *capacity = next;
  }
  memcpy(*buffer + *length, text, count);
  *length += count;
  (*buffer)[*length] = 0;
}

xt_value xt_stack_capture(const char *name, const char *message) {
  const char *header = name && name[0] ? name : "Error";
  char *buffer = NULL;
  size_t length = 0;
  size_t capacity = 0;
  xt_stack_append(&buffer, &length, &capacity, header);
  if (message && message[0]) {
    xt_stack_append(&buffer, &length, &capacity, ": ");
    xt_stack_append(&buffer, &length, &capacity, message);
  }
  xt_stack_append(&buffer, &length, &capacity, "\n");
  if (g_current_module != NULL) {
    xt_stack_append(&buffer, &length, &capacity, "    module: ");
    xt_stack_append(&buffer, &length, &capacity, g_current_module);
    xt_stack_append(&buffer, &length, &capacity, "\n");
  }
  for (int32_t index = g_stack_depth - 1; index >= 0; index--) {
    const xt_stack_entry *entry = &g_stack[index];
    char line[24];
    xt_stack_append(&buffer, &length, &capacity, "    at ");
    xt_stack_append(&buffer, &length, &capacity, entry->name && entry->name[0] ? entry->name : "anonymous");
    xt_stack_append(&buffer, &length, &capacity, " (");
    xt_stack_append(&buffer, &length, &capacity, entry->file && entry->file[0] ? entry->file : "<anonymous>");
    if (entry->line > 0) {
      snprintf(line, sizeof(line), ":%d", (int)entry->line);
      xt_stack_append(&buffer, &length, &capacity, line);
    }
    xt_stack_append(&buffer, &length, &capacity, ")\n");
  }
  xt_value result = xt_string_new(buffer ? buffer : "", length);
  free(buffer);
  return result;
}

xt_value xt_error_stack(xt_value error) {
  if (!XT_IS_OBJECT(error)) return XT_UNDEFINED;
  xt_object *object = (xt_object *)XT_GET_PTR(error);
  if (object->header.kind != XT_OBJECT_KIND_ERROR) return XT_UNDEFINED;
  return object->error_stack;
}

/* ------------------------------------------------------------------------- */
/* Fatal-signal diagnostics                                                  */
/* ------------------------------------------------------------------------- */

static char g_crash_report[16384];

static int xt_format_stack(char *out, size_t size) {
  int written = 0;
  /* While a bundle's module bodies run, name the module whose top-level code is
   * executing: every module shares one generated function, so its frames all
   * carry the entry file's coordinates. */
  if (g_current_module != NULL) {
    int count = snprintf(out, size, "    module: %s\n", g_current_module);
    if (count > 0) written = count;
  }
  for (int32_t index = g_stack_depth - 1; index >= 0 && written < (int)size; index--) {
    const xt_stack_entry *entry = &g_stack[index];
    int count = snprintf(out + written, size - (size_t)written, "    at %s (%s:%d)\n",
                         entry->name && entry->name[0] ? entry->name : "anonymous",
                         entry->file && entry->file[0] ? entry->file : "<anonymous>", (int)entry->line);
    if (count < 0) break;
    written += count;
  }
  return written < (int)size ? written : (int)size - 1;
}

#if defined(_WIN32)

static LONG WINAPI xt_fatal_exception(EXCEPTION_POINTERS *info) {
  unsigned long code =
      info && info->ExceptionRecord ? (unsigned long)info->ExceptionRecord->ExceptionCode : 0UL;
  int written = snprintf(g_crash_report, sizeof(g_crash_report), "\nxbintsc: fatal exception 0x%08lx\n",
                         code);
  written += snprintf(g_crash_report + written, sizeof(g_crash_report) - (size_t)written,
                      "    thread: %s\n", xt_gc_worker_thread ? "I/O worker" : "main");
  /* A fault inside a block the collector already released is a
   * use-after-free; naming the block turns a mystery crash into a lead. */
  if (info && info->ExceptionRecord) {
    unsigned long parameters = (unsigned long)info->ExceptionRecord->NumberParameters;
    uintptr_t access = (uintptr_t)info->ExceptionRecord->ExceptionInformation[0];
    uintptr_t address = (uintptr_t)info->ExceptionRecord->ExceptionInformation[1];
    written += snprintf(g_crash_report + written, sizeof(g_crash_report) - (size_t)written,
                        "    detail: %lu parameters, access 0x%llx, address 0x%llx\n", parameters,
                        (unsigned long long)access, (unsigned long long)address);
    if (address != 0) {
      written += xt_gc_debug_describe(address, g_crash_report + written,
                                      sizeof(g_crash_report) - (size_t)written);
    }
  }
  written += xt_format_stack(g_crash_report + written, sizeof(g_crash_report) - (size_t)written);
  _write(2, g_crash_report, (unsigned int)written);
  _exit(1);
  return EXCEPTION_EXECUTE_HANDLER;
}

void xt_install_crash_handler(void) { SetUnhandledExceptionFilter(xt_fatal_exception); }

#else

static void xt_fatal_signal(int sig) {
  int written = snprintf(g_crash_report, sizeof(g_crash_report), "\nxbintsc: fatal signal %d\n", sig);

  written += xt_format_stack(g_crash_report + written, sizeof(g_crash_report) - (size_t)written);
  ssize_t ignored = write(STDERR_FILENO, g_crash_report, (size_t)written);
  (void)ignored;
  _exit(128 + sig);
}

void xt_install_crash_handler(void) {
  signal(SIGSEGV, xt_fatal_signal);
  signal(SIGABRT, xt_fatal_signal);
  signal(SIGFPE, xt_fatal_signal);
  signal(SIGBUS, xt_fatal_signal);
#ifdef SIGILL
  signal(SIGILL, xt_fatal_signal);
#endif
}

#endif

#if defined(_WIN32)
/*
 * The UCRT validates its low-level I/O arguments and, when one is out of
 * range, calls the invalid-parameter handler. The default handler terminates
 * the process through `_invoke_watson`, which fast-fails with exit status
 * 0xC0000409. That makes POSIX-style calls such as `close(9999)` abort instead
 * of reporting `EBADF`. Install a no-op handler so the CRT returns its normal
 * error code (and sets `errno`) instead of crashing.
 */
static void __cdecl xt_noop_invalid_parameter_handler(const wchar_t *expression, const wchar_t *function_name,
                                                      const wchar_t *file_name, unsigned int line_number,
                                                      uintptr_t reserved) {
  (void)expression;
  (void)function_name;
  (void)file_name;
  (void)line_number;
  (void)reserved;
}
#endif

#if defined(_WIN32)
static UINT xt_console_saved_input_cp;
static int xt_console_input_cp_saved = 0;

static void xt_console_restore_input_cp(void) {
  if (xt_console_input_cp_saved) SetConsoleCP(xt_console_saved_input_cp);
}
#endif

void xt_set_program_args(int32_t argc, char **argv) {
#if defined(_WIN32)
  /* Keep stdout/stderr in binary mode so `\n` is not translated to `\r\n`,
     matching Node's output, and initialise Winsock before any extension uses
     sockets (the generated `main` calls this before running the program). */
  _setmode(_fileno(stdout), _O_BINARY);
  _setmode(_fileno(stderr), _O_BINARY);
  _set_invalid_parameter_handler(xt_noop_invalid_parameter_handler);
  /* TUI programs emit ANSI escapes; a console only interprets them with
   * ENABLE_VIRTUAL_TERMINAL_PROCESSING. Node/libuv enables this for TTY
   * output, so do the same before the program can draw anything. */
  {
    HANDLE console_out = GetStdHandle(STD_OUTPUT_HANDLE);
    HANDLE console_err = GetStdHandle(STD_ERROR_HANDLE);
    DWORD console_mode;
    if (console_out != NULL && console_out != INVALID_HANDLE_VALUE &&
        GetConsoleMode(console_out, &console_mode)) {
      SetConsoleMode(console_out, console_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
    if (console_err != NULL && console_err != INVALID_HANDLE_VALUE &&
        GetConsoleMode(console_err, &console_mode)) {
      SetConsoleMode(console_err, console_mode | ENABLE_VIRTUAL_TERMINAL_PROCESSING);
    }
  }
  /* stdin is read as bytes and decoded as UTF-8; a console encodes typed
   * characters with its input code page (936/GBK on a Chinese system), so
   * Chinese input arrives as GBK. Select UTF-8 for the console input while the
   * program runs, matching `chcp 65001`; restore the previous code page on
   * exit. */
  {
    HANDLE console_in = GetStdHandle(STD_INPUT_HANDLE);
    DWORD input_mode;
    if (console_in != NULL && console_in != INVALID_HANDLE_VALUE &&
        GetConsoleMode(console_in, &input_mode)) {
      if (!xt_console_input_cp_saved) {
        xt_console_saved_input_cp = GetConsoleCP();
        xt_console_input_cp_saved = 1;
        atexit(xt_console_restore_input_cp);
      }
      SetConsoleCP(CP_UTF8);
    }
  }
  WSADATA wsaData;
  WSAStartup(MAKEWORD(2, 2), &wsaData);
#endif
  xt_program_argc = argc;
  xt_program_argv = argv;
}

/*
 * `import.meta` support. The compiler resolves module URLs at build time, but
 * a self-hosted binary only knows where *it* lives, so `import.meta.url` is the
 * executable's own `file://` URL (and `dirname`/`filename` its path parts).
 * This lets the compiler locate an adjacent `runtime/` directory at run time.
 */
static xt_value xt_file_url(const char *path) {
  char url[4300];
  size_t j = 0;
  const char *prefix = "file://";
  for (; *prefix; prefix++) url[j++] = *prefix;
#if defined(_WIN32)
  url[j++] = XT_ARTIFACT_PATH_SEPARATOR;
#endif
  for (const char *p = path; *p && j < sizeof(url) - 1; p++) {
    url[j++] = (*p == '\\') ? XT_ARTIFACT_PATH_SEPARATOR : *p;
  }
  url[j] = 0;
  return xt_string_from_cstr(url);
}

xt_value xt_import_meta(xt_value name) {
  const char *prop = xt_string_data(name);
  /* The compiler stamps its version and target into `main`; `import.meta.build`
   * reports them without touching the executable path below. */
  if (prop != NULL && strcmp(prop, "build") == 0) return xt_build_info();
  const char *raw = (xt_program_argv && xt_program_argv[0]) ? xt_program_argv[0] : "";
  char resolved[4096];
  resolved[0] = 0;
  if (raw[0]) {
#if defined(_WIN32)
    if (_fullpath(resolved, raw, sizeof(resolved)) == NULL) resolved[0] = 0;
#else
    if (realpath(raw, resolved) == NULL) resolved[0] = 0;
#endif
  }
  const char *abs = resolved[0] ? resolved : raw;
  if (prop && strcmp(prop, "dirname") == 0) {
    char dir[4096];
    size_t n = strlen(abs);
    if (n >= sizeof(dir)) n = sizeof(dir) - 1;
    memcpy(dir, abs, n);
    dir[n] = 0;
    char *slash = strrchr(dir, '/');
#if defined(_WIN32)
    char *back = strrchr(dir, '\\');
    if (back && (!slash || back > slash)) slash = back;
#endif
    if (slash) {
      if (slash == dir) slash[1] = 0;
      else *slash = 0;
    }
    return xt_string_from_cstr(dir);
  }
  if (prop && strcmp(prop, "filename") == 0) return xt_string_from_cstr(abs);
  return xt_file_url(abs);
}

/* `import.meta` used as a value: the same `{ url, dirname, filename, build }`
 * view the getters above expose, so optional chains (`import.meta?.build`) and
 * assignments (`const meta = import.meta`) work instead of reading `undefined`.
 * The object is cached: `import.meta` is one object for the whole program. */
static xt_value xt_import_meta_value = 0;

xt_value xt_import_meta_object(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  xt_gc_add_root(&xt_import_meta_value);
  if (xt_import_meta_value != 0) return xt_import_meta_value;
  xt_value meta = xt_object_new();
  xt_object_set(meta, xt_string_from_cstr("url"), xt_import_meta(xt_string_from_cstr("url")));
  xt_object_set(meta, xt_string_from_cstr("dirname"), xt_import_meta(xt_string_from_cstr("dirname")));
  xt_object_set(meta, xt_string_from_cstr("filename"), xt_import_meta(xt_string_from_cstr("filename")));
  xt_object_set(meta, xt_string_from_cstr("build"), xt_build_info());
  xt_import_meta_value = meta;
  return meta;
}

void *xt_try_enter(void) {
  xt_try_frame *frame = (xt_try_frame *)calloc(1, sizeof(xt_try_frame));
  if (!frame) abort();
  frame->prev = g_try_top;
  frame->exception = XT_UNDEFINED;
  frame->stack_depth = g_stack_depth;
  g_try_top = frame;
  return (void *)frame;
}

xt_value xt_try_exception(void *framePtr) {
  xt_try_frame *frame = (xt_try_frame *)framePtr;
  if (!frame) return XT_UNDEFINED;
  /* A throw longjmps past the calls it unwinds; drop their shadow frames. */
  xt_stack_trim(frame->stack_depth);
  return frame->exception;
}

void xt_try_leave(void *framePtr) {
  xt_try_frame *frame = (xt_try_frame *)framePtr;
  if (frame && g_try_top == frame) {
    xt_stack_trim(frame->stack_depth);
    g_try_top = frame->prev;
    free(frame);
  }
}

/* Save/restore the innermost try frame. Generators use this to swap their own
 * exception stack in while they run on their private coroutine stack. */
void *xt_try_mark(void) { return (void *)g_try_top; }

void xt_try_restore(void *mark) { g_try_top = (xt_try_frame *)mark; }

/* A host (the GUI engine) can install a handler so an exception thrown by a
 * callback it invoked is reported as a page error instead of killing the
 * process. The handler only runs from a host-owned boundary that can resume
 * after the `longjmp`; `xt_throw` itself still terminates when nothing catches. */
static xt_uncaught_exception_handler g_uncaught_exception_handler = NULL;

void xt_set_uncaught_exception_handler(xt_uncaught_exception_handler handler) {
  g_uncaught_exception_handler = handler;
}

static void xt_print_uncaught(xt_value v) {
  xt_value stack = xt_error_stack(v);
  if (stack != XT_UNDEFINED) {
    xt_string *text = xt_as_string(stack);
    if (text) {
      fprintf(stderr, "Uncaught %s\n", xt_string_bytes(text));
      return;
    }
  }
  xt_value message = xt_to_string(v);
  xt_string *s = xt_as_string(message);
  fprintf(stderr, "Uncaught %s\n", xt_string_bytes(s));
}

void xt_uncaught_exception(xt_value v) {
  if (g_uncaught_exception_handler != NULL) {
    g_uncaught_exception_handler(v);
    return;
  }
  xt_print_uncaught(v);
  exit(1);
}

void xt_throw(xt_value v) {
  if (g_try_top) {
    g_try_top->exception = v;
    longjmp(g_try_top->buf, 1);
  }
  xt_print_uncaught(v);
  exit(1);
}
