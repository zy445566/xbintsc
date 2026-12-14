# Node extension: unimplemented

> Part of [Unimplemented syntax and features](../unimplemented.md) · [简体中文](../zh-CN/unimplemented/node.md)

The Node extension implements 22 modules plus the event-loop integration; the
implemented surface is documented page by page under
[Node extension: implemented](../implemented/node.md). This section records what
is missing or differs from Node.

## Contents

- [`fs`](./node/fs.md) — `watchFile`, asynchronous path-based streams, option callbacks
- [`fs/promises`](./node/fs-promises.md) — polling watcher latency, abort cannot interrupt syscalls, default pool size
- [Fully unimplemented modules](./node/modules.md) — `https`, `tls`, `cluster`, `vm`, ...
- [`worker_threads`](./node/worker-threads.md) — no port transfer, no real threads, no `BroadcastChannel`
- [Global objects and namespaces](./node/globals.md) — `global`, `__dirname`, `require` outside `node_modules`
- [Async and the event-loop model](./node/async.md) — blocking `net.connect`, no keep-alive, default-size offload pool
- [The Bun extension](./node/bun.md) — design example only

A module's implemented page links to its limitation page; when a limitation is
lifted, move the entry to the matching page under
`../implemented/node/`.
