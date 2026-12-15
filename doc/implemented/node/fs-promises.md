# `fs/promises`

> Part of [Node extension: implemented](../node.md) · [简体中文](../../zh-CN/implemented/node/fs-promises.md)

Location: `src/extensions/node/fs-promises/index.ts`, `runtime/ext_node/fs/async_*.c`,
`runtime/ext_node/fs/async_streams.c`, `runtime/ext_node/fs/promises.c`,
`runtime/ext_node/fs/watch.c`, `runtime/ext_node/fs/watch_backend.c`.

Every function submits a job to the runtime's asynchronous I/O pool
(`runtime/xt_async_io.c`): the blocking syscall runs on a worker thread and the
promise settles on the event loop. `await` therefore yields while a large read,
a slow network filesystem or a descriptor operation is in progress, and `then` /
`catch` keep the usual Promise semantics. Failures **reject** with the same
Node-shaped `Error` (with `code` / `errno` / `syscall` / `path`) that the
synchronous form throws.

`fs.promises` is also reachable from the `fs` module
(`import { promises as fsp } from "fs"`), and both namespaces expose a
`constants` object.

Promise exports: `readFile`, `writeFile`, `appendFile`, `mkdir`, `readdir`,
`rm`, `unlink`, `rmdir`, `rename`, `copyFile`, `cp`, `realpath`, `stat`,
`lstat`, `statfs`, `access`, `open`, `chmod`, `lchmod`, `chown`, `lchown`,
`truncate`, `utimes`, `lutimes`, `link`, `symlink`, `readlink`, `mkdtemp`,
`opendir`, `glob`, `watch`.

`readFile`, `writeFile`, `appendFile`, `cp`, `rm`, the
`FileHandle.readFile` / `writeFile` / `appendFile` forms and `watch` accept
`{ signal }`. An already-aborted signal rejects immediately;
aborting later rejects the pending promise with the signal's `reason` (an
`AbortError` by default) while the worker's result is discarded. A syscall that
has started cannot be interrupted, so the operation may still complete on disk.

## `FileHandle`

`open(...)` resolves to a **`FileHandle`** with: `read`, `write`, `readFile`,
`writeFile`, `appendFile`, `close`, `stat`, `truncate`, `chmod`, `chown`,
`utimes`, `sync`, `datasync`, `createReadStream`, `createWriteStream` and
`readableWebStream`. All methods are offloaded. `writeFile` / `appendFile`
support `{ flush: true }` (fsync after the write) and `{ signal }`.

Descriptor semantics match Node (libuv's `pread`/`pwrite`):

- `read(buffer, offset, length, position)` fills the caller's `Buffer`; a
  numeric `position` does **not** move the descriptor's file offset, so a later
  `readFile()` continues from wherever the caller left it.
- `readFile()` reads from the current position to end of file.
- `appendFile()` is `writeFile()` at the current position; open the handle with
  the `"a"` flag to append at end of file. `open(path, "a")` writes through
  `O_APPEND`, so every write lands at the end.

## `Dir`

`opendir()` resolves to a `Dir`. `readSync` / `closeSync` stay synchronous;
`read([callback])` / `close([callback])` invoke the callback on a microtask and
return a Promise when the callback is omitted. `Dir` is also an async iterator
(`for await (const entry of dir)`). A closed `Dir` raises `ERR_DIR_CLOSED` on
further reads and closes.

## Streams

`FileHandle.createReadStream`, `createWriteStream` and `readableWebStream`
produce real asynchronous streams: each chunk read or write is a job on the I/O
pool, so reading a slow filesystem does not block timers or other awaits.

- `createReadStream([options])` honours `start` (default: the handle's current
  position), `end` (inclusive), `highWaterMark`, `encoding`, `autoClose` and
  `signal`. It is async-iterable, supports `on("data")` / `pipe`, and
  `pause()` / `resume()` stop and restart the read pump. `autoClose` closes the
  handle at EOF (or on error/abort), like Node.
- `createWriteStream([options])` honours `start`, `highWaterMark`, `autoClose`,
  `flush` and `signal`. `write()` returns `false` once the queued bytes reach
  `highWaterMark`, and `drain` is emitted when the queue empties; `write()`
  callbacks and the `end()` callback fire after the corresponding chunk is on
  disk. `bytesWritten` / `writableLength` track progress.
- `readableWebStream([options])` exposes the same chunks through a WHATWG
  `ReadableStream` backed by the read stream's async iterator.

## `watch`

`watch(filename[, options])` returns an async iterator of
`{ eventType, filename }` records (Node's promise API), supporting
`{ recursive, signal }`. `fs.watch` returns the emitter-shaped `FSWatcher`
instead. Both are backed by `runtime/ext_node/fs/watch_backend.c`: a thread per
watcher snapshots the file, or the directory tree when `recursive` is set, every
100 ms and reports `rename` (created/removed) and `change` (mtime/size) events
on the reactor. A missing path throws from `fs.watch` and rejects the iterator's
first `next()` for `fs.promises.watch`. The iterator keeps the event loop alive
while a `next()` is pending; `return()` (or aborting `{ signal }`) closes the
watcher and stops its polling thread.

## Worker pool

Work runs on a pool of worker threads (four by default). `UV_THREADPOOL_SIZE`
(Node's variable) or the xbintsc-only `XT_ASYNC_WORKERS` overrides it at start
up (1–1024), so a program that fires many blocking operations at once can widen
the pool instead of queueing behind four workers. Completions are dispatched in
submission order per worker; a job never blocks another `await`, a timer or a
socket callback.

```ts
import { readFile, writeFile, open } from "fs/promises";

async function main(): Promise<void> {
  await writeFile("/tmp/a.txt", "hi");
  console.log(await readFile("/tmp/a.txt"));
  const handle = await open("/tmp/a.txt", "r");
  console.log(await handle.readFile("utf8"));
  const writer = await open("/tmp/b.txt", "w");
  const stream = writer.createWriteStream();
  stream.end("bye");
  await new Promise<void>((resolve) => stream.on("close", resolve));
}
main();
```

Known deviations are listed in [Unimplemented: `fs/promises`](../../unimplemented/node/fs-promises.md).
