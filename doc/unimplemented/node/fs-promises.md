# `fs/promises` gaps

> Part of [Node extension: unimplemented](../node.md) · [简体中文](../../zh-CN/unimplemented/node/fs-promises.md)

`fs/promises` now offloads its blocking I/O to the async I/O pool and matches
Node for descriptor offsets, `Dir`, watching, cancellation and `FileHandle`
streams (the implemented surface is in
[implemented: `fs/promises`](../../implemented/node/fs-promises.md)); the
remaining differences are narrower:

- `watch` is a **polling** backend: each watcher snapshots the path every 100 ms
  and compares modification times and sizes. It is portable and reports the same
  `rename` / `change` events, but it has up to 100 ms latency, coalesces events
  within one poll, always reports the filename as a string (no
  `{ encoding: "buffer" }`) and does not implement `persistent` / `unref`.
- An `AbortSignal` rejects the pending promise immediately, but a blocking
  syscall that already started cannot be interrupted: the worker finishes it and
  the result is discarded, so the operation may still have taken effect.
- The pool defaults to four workers (Node's default). `UV_THREADPOOL_SIZE` or
  `XT_ASYNC_WORKERS` widens it at start up, but operations submitted beyond the
  pool size still queue behind the workers (they never block the event loop).
- `FileHandle.readableWebStream` exposes the read stream's `Buffer` chunks
  (Node hands out `Uint8Array`s) and only the default stream type; the
  `{ type: "bytes" }` variant is not implemented.
- `fs.watchFile` / `fs.unwatchFile` remain API-shaped objects that never fire;
  only `fs.watch` and `fs.promises.watch` use the real backend.
- The `fs.promises.watch` iterator keeps the event loop alive only while a
  `next()` promise is pending, so an idle iterator does not pin the process
  (Node's watcher is persistent until closed). Since xbintsc's `for await` does
  not call the iterator's `return()` on early exit, a `break` leaves the polling
  thread running until the process exits; call `return()` / abort the signal to
  stop it deterministically.
