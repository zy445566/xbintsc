/*
 * xbintsc runtime — exceptions and the shadow call stack.
 *
 * Included by `rt_internal.h` after the execution header, because a coroutine
 * `_setjmp`s its own exception boundary inside the frame it returns to. `throw`
 * itself and the console live in the public `rt_io.h`; these are the frame and
 * stack internals the runtime units share.
 */

#ifndef XT_RT_INTERNAL_IO_H
#define XT_RT_INTERNAL_IO_H

/* Exception-frame plumbing shared with the generator runtime. The struct is
 * public so a coroutine can `_setjmp` its own boundary directly (a `setjmp`
 * must run in the frame it returns to, never in a helper). */
typedef struct xt_try_frame {
  jmp_buf buf;
  struct xt_try_frame *prev;
  xt_value exception;
  /* Shadow-stack depth when the protected region was entered; restored when
   * the region is left (normally or through a throw) so frames from unwound
   * calls do not leak into later stack traces. */
  int32_t stack_depth;
} xt_try_frame;
/* Save a try frame with clang's `_setjmp` built-in.
 *
 * The generated IR passes the frame explicitly because it is already IR and
 * clang will not rewrite it. This C helper instead calls `_setjmp(buf)` and lets
 * clang supply the frame: on Windows x64 it injects the caller's frame address
 * (`@llvm.frameaddress(0)`) into `_JUMP_BUFFER.Frame` so `longjmp` can feed it
 * to `RtlUnwind`; on Windows ARM64, where the UCRT has no `_setjmp`, it lowers
 * the call to `_setjmpex` with the entry stack pointer (`@llvm.sponentry`). On
 * Linux/macOS `_setjmp` takes only the buffer and pairs with `longjmp`.
 * `_setjmp` is used rather than the exported `setjmp` symbol, whose Windows ABI
 * is an incompatible two-argument routine. */
#define xt_try_setjmp(framePtr) _setjmp(((xt_try_frame *)(framePtr))->buf)
void *xt_try_mark(void);
void xt_try_restore(void *mark);

/* -- shadow call stack and diagnostics (xt_io/exception.inc) --------------- */
/* Generated code pushes a frame on entry and pops it before returning, so an
 * Error can capture a JavaScript-level stack without any debug metadata. Frame
 * strings live in the module's static data and are never freed. The push, pop
 * and set-line entry points are the public ABI in `rt_io.h`; these are the
 * internals shared with the try machinery. */
int32_t xt_stack_depth(void);
/* Restore the depth saved by a try frame after unwinding inner calls. */
void xt_stack_trim(int32_t depth);
/* Format `Name: message` plus the current frames as an `Error.stack` string. */
xt_value xt_stack_capture(const char *name, const char *message);
/* The captured stack of an error object, or XT_UNDEFINED. */
xt_value xt_error_stack(xt_value error);
/* Best-effort stack dump on a fatal native signal / unhandled exception. */
void xt_install_crash_handler(void);

#endif /* XT_RT_INTERNAL_IO_H */
