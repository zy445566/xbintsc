/*
 * xbintsc runtime — execution: coroutines, generators and async functions.
 *
 * Included by `rt_internal.h` after the containers. A coroutine owns a private C
 * stack, so a generator or an `async` body can suspend inside a plain C call and
 * resume later. The promise helpers here are the ones those state machines use;
 * the JavaScript-visible `Promise` surface is the public ABI in `rt_events.h`.
 */

#ifndef XT_RT_INTERNAL_EXECUTION_H
#define XT_RT_INTERNAL_EXECUTION_H

/* Stackful coroutines (xt_coroutine.c). A coroutine owns a private C stack and
 * switches to it with `ucontext`/fibers; `enter` runs until the body calls
 * `leave`. Exception frames and GC stack regions are swapped alongside the C
 * stack. Generators and async functions own one each. */
typedef struct xt_coroutine xt_coroutine;
xt_coroutine *xt_coroutine_create(void (*entry)(void *), void *arg);
void xt_coroutine_enter(xt_coroutine *co);
void xt_coroutine_leave(xt_coroutine *co);
/* The coroutine whose body is currently executing, or NULL on the main stack. */
xt_coroutine *xt_coroutine_current(void);
int xt_coroutine_is_current(xt_coroutine *co);
void xt_coroutine_gc_trace(xt_coroutine *co);
void xt_coroutine_release(xt_coroutine *co);

/* Stackful generators (xt_generator.c). */
int xt_is_generator(xt_value value);
xt_value xt_generator_new(xt_value function, xt_value thisValue, int32_t argc, xt_value *argv);
xt_value xt_generator_next(xt_value generator, xt_value sent);
xt_value xt_generator_return(xt_value generator, xt_value value);
xt_value xt_generator_throw(xt_value generator, xt_value error);
xt_value xt_yield(xt_value value);
xt_value xt_yield_star(xt_value delegate);
int xt_generator_has_next(xt_value generator);
xt_value xt_generator_iter_value(xt_value generator);
/* Async-generator support. `xt_generator_await` handles an `await` inside an
 * async generator and returns 1; it returns 0 when no async generator is
 * running (ordinary/async code handles the await itself). */
int xt_generator_await(xt_value value, xt_value *result);
void xt_generator_wake(void *generator, xt_value value, int rejected);
int xt_is_async_generator(xt_value value);
/* `[Symbol.asyncIterator]()` for a generator object. */
xt_value xt_async_iterator_method(void);
/* `for await...of`: resolve the async iteration protocol once, then pull one
 * step per call. Both return a promise for the step object. */
xt_value xt_async_iter_open(xt_value value);
xt_value xt_async_iter_next(xt_value iterator);

/* Async coroutines (xt_async.c). Calling an `async` function runs its body on
 * a coroutine that suspends at a pending `await` and resumes when the awaited
 * promise settles, so the event loop can make progress in between. */
#define XT_PROMISE_PENDING 0
#define XT_PROMISE_FULFILLED 1
#define XT_PROMISE_REJECTED 2
int xt_is_promise(xt_value value);
xt_value xt_async_call(xt_value function, xt_value thisValue, int32_t argc, xt_value *argv);
/* Resume `async` with the settlement of the promise it awaited. Called by the
 * microtask runner when the promise settles. */
void xt_async_wake(void *async, xt_value value, int rejected);
/* Create a pending promise / settle an existing one (used by xt_async.c). */
xt_value xt_promise_create(void);
void xt_promise_fulfill(xt_value promise, xt_value value);
void xt_promise_reject_value(xt_value promise, xt_value value);
/* `-1` when `value` is not a promise, otherwise PENDING / FULFILLED / REJECTED. */
int xt_promise_state_of(xt_value value);
xt_value xt_promise_value_of(xt_value value);
/* Register a coroutine to resume when `promise` settles (it must be pending). */
void xt_promise_add_async_waiter(xt_value promise, void *async);
/* Queue a microtask that resumes `async` with an already settled value. */
void xt_promise_queue_async_wake(void *async, xt_value settled, int rejected);

/* Kind-specific collector hooks for the kinds this header represents; the
 * translation unit that owns each representation implements them. */
void xt_promise_gc_trace(xt_header *header);
void xt_promise_gc_release(xt_header *header);
void xt_generator_gc_trace(xt_header *header);
void xt_generator_gc_release(xt_header *header);
void xt_async_gc_trace(xt_header *header);
void xt_async_gc_release(xt_header *header);
void xt_async_iterator_gc_trace(xt_header *header);

#endif /* XT_RT_INTERNAL_EXECUTION_H */
