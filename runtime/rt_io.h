/*
 * xbintsc runtime ABI — exceptions, console and diagnostics.
 *
 * Included by `rt.h`. `throw`, `try`/`catch` frames, the JavaScript-level shadow
 * stack that `Error.stack` captures, the `console` methods and `print`, plus the
 * runtime's own heap diagnostics. I/O extensions build their errors through the
 * same exception machinery.
 */

#ifndef XT_RT_IO_H
#define XT_RT_IO_H

/* -- exceptions ----------------------------------------------------------- */
void xt_throw(xt_value v);
/**
 * Report an exception that a host-owned callback boundary caught. With a host
 * handler installed (the GUI engine) the handler decides how to surface it;
 * otherwise this prints like `xt_throw` and exits.
 */
typedef void (*xt_uncaught_exception_handler)(xt_value error);
void xt_set_uncaught_exception_handler(xt_uncaught_exception_handler handler);
void xt_uncaught_exception(xt_value error);
/** Allocate and push a `try` frame; the returned pointer is the `setjmp` buffer. */
void *xt_try_enter(void);
xt_value xt_try_exception(void *frame);
void xt_try_leave(void *frame);
/**
 * JavaScript-level shadow stack. Generated code pushes `(name, file, line)` on
 * function entry and pops before returning; `Error` construction walks it to
 * build `.stack`, and a fatal native signal dumps it. The strings are static
 * module data, so the runtime never owns them.
 */
void xt_stack_push(const char *name, const char *file, int32_t line);
void xt_stack_pop(void);
/** Set the innermost frame's line (called just before `new Error(...)`). */
void xt_stack_set_line(int32_t line);

/* -- console / output ----------------------------------------------------- */
void xt_console_log(int32_t argc, xt_value *argv);
void xt_console_info(int32_t argc, xt_value *argv);
void xt_console_warn(int32_t argc, xt_value *argv);
void xt_console_error(int32_t argc, xt_value *argv);
xt_value xt_console_dir(int32_t argc, xt_value *argv);
xt_value xt_console_trace(int32_t argc, xt_value *argv);
xt_value xt_console_assert(int32_t argc, xt_value *argv);
xt_value xt_console_count(int32_t argc, xt_value *argv);
xt_value xt_console_count_reset(int32_t argc, xt_value *argv);
xt_value xt_console_group(int32_t argc, xt_value *argv);
xt_value xt_console_group_end(int32_t argc, xt_value *argv);
xt_value xt_console_table(int32_t argc, xt_value *argv);
xt_value xt_console_time(int32_t argc, xt_value *argv);
xt_value xt_console_time_end(int32_t argc, xt_value *argv);
xt_value xt_console_time_log(int32_t argc, xt_value *argv);
/** The global `console` object: one cached object whose methods are closures,
 * so `const log = console.log` / `console.error.bind(console)` work. */
xt_value xt_console_object(int32_t argc, xt_value *argv);
void xt_print(xt_value v);
void xt_println(xt_value v);

/* -- diagnostics ---------------------------------------------------------- */
size_t xt_heap_bytes(void);
size_t xt_heap_allocations(void);

#endif /* XT_RT_IO_H */
