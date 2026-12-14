# `stream/promises`

> Part of [Node extension: implemented](../node.md) · [简体中文](../../zh-CN/implemented/node/stream-promises.md)

Location: `src/extensions/node/stream-promises/index.ts`,
`runtime/ext_node/stream/pipeline.c`

`pipeline(...)` and `finished(stream)` are implemented on the synchronous stream
model: the work happens on the calling stack and the promise is settled when it
returns (or when the observed stream emits its completion event).

## `pipeline(source, ...transforms, destination)`

- **Sources**: any readable node stream — `fs.createReadStream`,
  `Readable.from(...)`, a `Readable` built with a `read` hook, `Duplex`,
  `Transform`, `PassThrough` — or an object with a `_path` property (the fs
  stream descriptors). fs read streams are pumped through their `data` events.
- **Transforms**: `zlib.createGzip()` and the other zlib descriptors
  (see [`zlib`](./zlib.md)), `PassThrough` (no-op), or a user `Transform` /
  `Duplex`. A user transform receives the whole payload as one chunk and its
  emitted chunks are collected; its callback must be called synchronously.
- **Destinations**: any writable node stream (`fs.createWriteStream`, a
  `Writable`, `Duplex`, `Transform`, `PassThrough`) or an object with `_path`.
- Resolves with `undefined` once the destination has been written and ended.
- Rejects with an `Error` on failure: an unreadable source, an unsupported
  argument (`TypeError`), a failed open/write (`code: "ENOENT"` / `"EIO"`) or
  corrupt compressed data (`code: "Z_DATA_ERROR"`). Failures are no longer
  swallowed.

## `finished(stream)`

Resolves when the stream emits `end`, `finish` or `close`; rejects with the
emitted error. A stream that already ended resolves immediately. fs read streams
are drained to `end`.

## Limitations

The pipeline is **synchronous and byte-oriented**:

- Async transform callbacks, timers and socket-backed producers do not delay the
  pipeline; only data emitted before the call returns is seen.
- `objectMode` chunks are stringified (or, for Buffers/typed arrays, appended as
  bytes); chunk boundaries are not preserved.
- The whole payload is held in memory: there is no backpressure and no partial
  flush.
- zlib transforms process the complete payload at once, not chunk by chunk.
