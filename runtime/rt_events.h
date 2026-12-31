/*
 * xbintsc runtime ABI — promises, async and the host event loop.
 *
 * Included by `rt.h`. The generated `main` runs the program body, then drains
 * microtasks and the reactor so timers, sockets and settled promises can fire.
 * Hosts that own their main loop (a GUI toolkit, an embedder) pump the reactor
 * through `xt_loop_poll` instead. The JS timer globals and the monotonic clock
 * behind `performance.now()` belong to this subsystem.
 */

#ifndef XT_RT_EVENTS_H
#define XT_RT_EVENTS_H

/* -- promises / async ----------------------------------------------------- */
xt_value xt_promise_resolve(xt_value value);
xt_value xt_promise_reject(xt_value value);
xt_value xt_promise_ctor(int32_t argc, xt_value *argv);
xt_value xt_promise_static(xt_value name, int32_t argc, xt_value *argv);
/** Unwrap an awaited value: promises yield their value, everything else is itself. */
xt_value xt_await(xt_value value);
/** Run queued promise reactions; called once the program body finishes. */
void xt_drain_microtasks(void);
/** Mark `value` (a promise) as observed, so its rejection is not reported. */
void xt_promise_observe_value(xt_value value);
/**
 * Host hook for an unhandled rejection. Return non-zero when the host reported
 * it and the default fatal exit should be suppressed (the GUI engine turns it
 * into a window `unhandledrejection` event).
 */
typedef int (*xt_unhandled_rejection_handler)(xt_value reason, xt_value promise);
void xt_set_unhandled_rejection_handler(xt_unhandled_rejection_handler handler);
/** Print rejected promises that no handler ever observed; returns how many. */
int xt_promise_report_unhandled(void);

/* -- host event loop ------------------------------------------------------ */
/* A small poll(2)/WSAPoll reactor for host extensions (node's net/dgram/http).
 * The generated `main` calls `xt_run_event_loop()` after the program body so
 * I/O callbacks can fire; it returns once no descriptors remain registered. */
#define XT_IO_READ 1
#define XT_IO_WRITE 2
typedef void (*xt_io_handler)(void *userdata, int events);
int xt_loop_add(int fd, int events, xt_io_handler handler, void *userdata);
void xt_loop_update(int fd, int events);
void xt_loop_remove(int fd);
void xt_run_event_loop(void);
int xt_loop_has_work(void);

/**
 * Run one iteration of the reactor, waiting up to `timeout_ms` for readiness
 * (`< 0` blocks until an event arrives, `0` polls without sleeping), and then
 * fire any timers that have come due. The wait is shortened to the nearest
 * timer deadline so a timer-only program still sleeps. Returns the number of
 * active watchers (descriptors plus timers) still registered, or a negative
 * value when the wait itself failed.
 *
 * Hosts that own their main loop (a GUI toolkit, an embedder, ...) call this
 * periodically instead of `xt_run_event_loop` so timers, sockets and promise
 * microtasks keep draining between their own events. When there is no work it
 * returns immediately, so a host with no I/O is unaffected.
 */
int xt_loop_poll(int timeout_ms);

/**
 * A host-provided main loop. When set, `xt_run_event_loop` delegates to it
 * instead of blocking in `poll(2)`/`WSAPoll`. This lets an extension drive the process
 * main loop (e.g. a window toolkit on the UI thread) while still pumping the
 * reactor through `xt_loop_poll`. Call with `NULL` to restore the default.
 */
typedef void (*xt_main_loop_fn)(void);
void xt_loop_set_main(xt_main_loop_fn fn);

/* -- timers --------------------------------------------------------------- */
/* The JS timer globals, implemented on top of the reactor above. Each returns
 * a numeric id (or `undefined` for the `clear*` pair); callbacks are ordinary
 * closure values and extra arguments after the delay are forwarded to them. */
xt_value xt_set_timeout(int32_t argc, xt_value *argv);
xt_value xt_clear_timeout(int32_t argc, xt_value *argv);
xt_value xt_set_interval(int32_t argc, xt_value *argv);
xt_value xt_clear_interval(int32_t argc, xt_value *argv);
/* Timer ids are numbers; these back `unref()` / `ref()` / `hasRef()`. An
 * unref'd timer still fires while the loop runs for other work, but cannot keep
 * the process alive on its own (Node's semantics; `AbortSignal.timeout` uses
 * it so a one-shot program exits after its response). */
void xt_timer_set_ref(double id, int ref);
int xt_timer_has_ref(double id);
/* `setImmediate` runs on the timer queue with a zero delay; `clearImmediate`
 * is an alias of `clearTimeout` (ids share one namespace). */
xt_value xt_set_immediate(int32_t argc, xt_value *argv);
xt_value xt_clear_immediate(int32_t argc, xt_value *argv);
/* Schedule `callback` on the promise microtask queue (same FIFO as `.then`). */
xt_value xt_queue_microtask(int32_t argc, xt_value *argv);

/** Milliseconds since the program's time origin — the clock behind
 * `performance.now()` and the timestamp an animation-frame callback receives. */
double xt_monotonic_ms(void);

#endif /* XT_RT_EVENTS_H */
