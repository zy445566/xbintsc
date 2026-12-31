# Async and the event-loop model

> Part of [Node extension: unimplemented](../node.md) · [简体中文](../../zh-CN/unimplemented/node/async.md)

Implemented:

- Core event loop `runtime/xt_loop.c` (a `poll(2)`/`WSAPoll` reactor); `net` / `dgram` / `http` are all built on it.
- Async I/O offload `runtime/xt_async_io.c`: blocking file and HTTP-client work runs on a worker pool (four threads by default, `UV_THREADPOOL_SIZE` / `XT_ASYNC_WORKERS` configurable) and completes on the reactor, so `fs/promises` and `fetch` do not stall timers or sockets.
- `Promise`, `async` / `await` are available (see the core documents); `fs/promises` returns Promises that settle from the reactor, and its I/O methods accept `{ signal }` cancellation.
- Timers are available as globals: `setTimeout` / `clearTimeout` / `setInterval` / `clearInterval` run on the core reactor and keep the process alive until no timer remains.
- A standalone `EventEmitter` is provided by the `events` module (also a global constructor); streams and sockets additionally carry internal emitter methods (`on` / `addListener` / `once` / `off` / `removeListener` / `emit`).

Still unimplemented:

- Node's `Timeout` object (`setTimeout` returns a numeric id; `setImmediate` and `queueMicrotask` exist as globals).
- File watching uses a **polling** backend: `fs.watch` / `fs.promises.watch` work (100 ms snapshot thread, `rename` / `change` events, `recursive`, `signal`), but there is no inotify / kqueue / `ReadDirectoryChangesW`; `watchFile` / `unwatchFile` remain inert.
- Callback-style `fs.readFile` / `fs.writeFile` / … are still unsupported (use `fs/promises` or the `*Sync` forms). `Dir.read` / `Dir.close` follow Node: callbacks run on a microtask and the no-callback forms return a Promise.
- On streams and sockets the built-in `once` is equivalent to `on` (no "remove after firing once" semantics); the `events` module's `EventEmitter` does implement real `once`.
- `net`'s `connect` is still a blocking `connect(2)` performed before the socket joins the reactor; HTTP responses require `Connection: close`, with no keep-alive / chunked transfer / pipelining. `fetch` has no TLS and buffers the whole body before resolving.
- The offload pool defaults to four workers (Node's default); `UV_THREADPOOL_SIZE` / `XT_ASYNC_WORKERS` widens it, but `fetch` does not accept `AbortSignal` cancellation yet (`fs/promises` does).
