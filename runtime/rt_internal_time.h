/*
 * xbintsc runtime — the clock.
 *
 * Included by `rt_internal.h`. Two clocks, deliberately distinct: monotonic
 * milliseconds since the program's time origin (`performance.now`, animation
 * frames, timer deadlines) and wall-clock milliseconds (`Date`). The generated
 * `main` snapshots the origin at startup through `xt_gc_init`, before the module
 * bodies can observe it.
 */

#ifndef XT_RT_INTERNAL_TIME_H
#define XT_RT_INTERNAL_TIME_H

/* xbintsc clock helpers (xt_loop.c): monotonic milliseconds for
 * `performance.now`, wall-clock milliseconds for `Date`. */
/** Snapshot the `performance.now()` time origin (the generated `main` calls
 * this at startup through `xt_gc_init`). */
void xt_time_init(void);
/* `xt_monotonic_ms` is the public ABI (see `rt_events.h`); the wall clock is
 * only read by the standard library's `Date`. */
double xt_wallclock_ms(void);

#endif /* XT_RT_INTERNAL_TIME_H */
