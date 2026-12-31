# Async, promises and generators

> Part of [Implemented syntax and features](../implemented.md) · [简体中文](../zh-CN/implemented/async.md)

Location: `runtime/xt_async.c`, `runtime/xt_coroutine.c`, `runtime/xt_promise.c`, `runtime/xt_promise_static.c`,
`runtime/xt_generator.c`, `runtime/xt_loop.c`, `runtime/xt_async_io.c`,
`runtime/xt_performance.c`.

## async / await

- `async` closures are marked with `xt_function_set_async`; calling one runs the body on a stackful coroutine (`xt_coroutine.c`, `xt_async.c`) and immediately returns a promise.
- The body runs synchronously until the first `await` of a pending promise, then suspends; settlement queues a microtask that resumes the coroutine.
- An exception that escapes the body rejects that promise instead of throwing synchronously.
- `await` on a non-promise or settled promise keeps the synchronous fast path and raises on rejection. A **thenable** (an object or function with a callable `then`) is adopted through the specification's `PromiseResolve`: `await client.responses.create(...)` settles on whatever the SDK's `APIPromise` resolves to, and a rejecting thenable throws inside the awaiting function.
- Promise resolution adopts thenables everywhere, not just in `await`: a `.then`/`.catch`/`finally` handler or an `async` function that returns a thenable chains to it. Resolving a promise with itself rejects it with `Chaining cycle detected for promise #<Promise>`.
- Each `async` call owns a private stack and swaps its `try` frame stack and GC stack region, so `await` survives `try`/`finally`, loops and closures. A promise settled from a timer, a socket callback, an offloaded file operation or another coroutine resumes the suspended body on the microtask queue.

## async generators

- `async function*` closures are marked with `xt_function_set_async_generator`; each `.next()` / `.throw()` / `.return()` enqueues a request and returns a promise.
- The body runs on the generator coroutine and may suspend at either `yield` or `await`; `xt_generator_await` parks it on the awaited promise and leaves the current request pending until the next yield or completion.
- `for await...of` lowers to `xt_async_iter_open` / `xt_async_iter_next` + `xt_await`, so it consumes both async iterables and the synchronous iteration protocol. `Symbol.asyncIterator` is supported.
- `yield*` inside an async generator awaits an async delegate step by step (for example `yield* handle.createReadStream()`), while a synchronous generator keeps the synchronous delegation path.

## Generators

- `function*` / `yield` / `yield*`, with `.next()` / `.throw()` / `.return()`, is implemented on the same stackful-coroutine runtime.
- `for...of`, spread and delegation are supported.

## Promise

- Microtask queue (`xt_microtasks`); `xt_promise_ctor/resolve/reject/static` (including `withResolvers`), instance `then` / `catch` / `finally`.
- `Promise.all` / `allSettled` / `race` / `any` consume any iterable (an array, a `Map`, a `Set`, a generator, …); a non-iterable argument rejects the returned promise with a `TypeError`. `Promise.race([])` stays pending and `Promise.any([])` rejects with an empty `AggregateError`, as in JavaScript.
- `xt_drain_microtasks` empties the queue at program exit, and the event loop drains it between callbacks.
- `xt_await` queues a microtask for a non-promise or settled value, and suspends the running async coroutine on a pending promise until it settles.
- Unhandled rejections are fatal, like Node's default `--unhandled-rejections=throw`. A promise that rejects and is never observed — no `.then` / `.catch`, no `await`, not adopted by another promise — is reported as `Unhandled promise rejection` on stderr once the event loop drains, and the process exits with status 1. The case this protects is the entry point: a program's `main()` is usually `async`, so an exception escaping it would otherwise reject an unobserved promise and the process would print nothing and exit 0. Attaching a handler later, even from a timer, still counts as observed.

## Timers and the event loop

- `setTimeout` / `clearTimeout` / `setInterval` / `clearInterval` / `setImmediate` / `clearImmediate` / `queueMicrotask` and `performance.now` (monotonic fractional milliseconds).
- Timers use numeric ids; `unref()` / `ref()` / `hasRef()` are available on the id, so `AbortSignal.timeout` and libraries that unref a timer behave like Node (an unref'd timer cannot keep the process alive). `Timeout` / `Immediate` objects are not implemented.
- A promise settled from a timer can be awaited: the async body suspends on the pending promise and resumes when the timer fires. Sockets and servers (`net`, `http`, `dgram`) deliver their callbacks on the same loop.
- `fetch` and `fs/promises` are reactor-driven rather than blocking — see the next section.

## Asynchronous I/O offload

- `runtime/xt_async_io.c` owns a pool of worker threads (four by default, created lazily). `UV_THREADPOOL_SIZE` or the xbintsc-only `XT_ASYNC_WORKERS` sizes it at start up (1–1024). Jobs are split in two halves: a `run` function on a worker that may only touch plain C memory, and a `complete` function on the main thread that builds values and settles the promise. The split is what keeps the collector and the value model single-threaded.
- A completed job wakes the `poll(2)`/`WSAPoll` reactor through a self-pipe (POSIX) or a loopback UDP socket (Windows); the reactor also polls the pool, so a failed wakeup degrades to a short wait instead of a hang.
- While a job is queued or running, up to four values per job (its promise, and for `fetch` the headers object) are kept in the job's root slots and scanned by the collector.
- `fetch` runs each request/redirect hop as a job; `fs/promises` runs every file and descriptor operation as a job. Neither blocks timers, sockets or other `await`s. `fs/promises` operations accept `{ signal }`: abort rejects the pending promise immediately, and the worker's eventual result is discarded.
- The event loop stays alive while jobs are outstanding (`xt_loop_has_work`), and exits once the pool is idle again.

Known limits of the asynchronous surface (streaming/abortable `fetch`, polling
`fs.watch` backend, default pool size) are listed in
[Runtime deviations](../unimplemented/deviations.md) and the Node pages.
