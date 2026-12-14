# Node extension: implemented

> Part of [Implemented syntax and features](../implemented.md) · [简体中文](../zh-CN/implemented/node.md)

Location: `src/extensions/node/`, `runtime/ext_node/`

The `node` extension is optional: enable it with `--ext node` (or
`"extensions": ["node"]` in `xbintsc.config.json`). It is a platform extension:
one subdirectory per Node module, pairing the TypeScript exports with the C
implementation. Adding a module does not change the core compiler; the extension
contract is described in [Extension mechanism](./extensions.md).

Using a Node-only global without the extension is a compile error with the
enabling flag: `global 'process' is provided by the 'node' extension; pass
--ext node` (`Buffer`, `EventEmitter`, `path`, `stream`, … report the same).

Every module has its own page so a change to one module does not collide with
work on another. Missing or different behaviour is recorded under
[Node extension: unimplemented](../unimplemented/node.md).

## Modules

| Module | Page | Notes |
| --- | --- | --- |
| `fs` | [fs](./node/fs.md) | synchronous API only |
| `fs/promises` | [fs/promises](./node/fs-promises.md) | reactor-driven file and `FileHandle` operations on the async I/O pool |
| `path` | [path](./node/path.md) | `path.<name>(...)` namespace calls |
| `os` | [os](./node/os.md) | `os.<name>(...)` namespace calls |
| `process` | [process](./node/process.md) | object: methods and properties |
| `buffer` | [buffer](./node/buffer.md) | `Buffer` keeps its bytes in an `ArrayBuffer` store, not in properties |
| `stream` | [stream](./node/stream.md) | `Readable` / `Writable` / `Duplex` / `Transform` / `PassThrough` |
| `stream/promises` | [stream/promises](./node/stream-promises.md) | `pipeline` and `finished` over the synchronous stream model |
| `stream/web` | [stream/web](./node/stream-web.md) | WHATWG streams, re-exported from the core runtime |
| `net` | [net](./node/net.md) | TCP server and client |
| `dgram` | [dgram](./node/dgram.md) | UDP sockets |
| `http` | [http](./node/http.md) | server and client, `Connection: close` |
| `tls` | [tls](./node/tls.md) | mbedTLS client/server (`node-tls` link feature) |
| `http2` | [http2](./node/http2.md) | nghttp2 h2c and TLS/ALPN (`http2` link feature) |
| `child_process` | [child_process](./node/child-process.md) | `spawnSync` / `spawn` / `execFile` / `execSync` |
| `events` | [events](./node/events.md) | `EventEmitter` (global and named export) |
| `util` | [util](./node/util.md) | formatting, inspection and predicates |
| `querystring` | [querystring](./node/querystring.md) | parse / stringify / escape |
| `readline` | [readline](./node/readline.md) | line/question reader over stdin, cursor helpers |
| `assert` | [assert](./node/assert.md) | assertion functions |
| `test` | [test](./node/test.md) | minimal TAP runner |
| `crypto` | [crypto](./node/crypto.md) | `createHash` (SHA-1 / SHA-256) |
| `url` | [url](./node/url.md) | `pathToFileURL` / `fileURLToPath` |
| `zlib` | [zlib](./node/zlib.md) | gzip / zlib / raw DEFLATE, both directions; sync helpers and pipeline transforms |
| `worker_threads` | [worker_threads](./node/worker-threads.md) | process-isolated workers: two-way messaging, `MessageChannel`, structured clone |

Additional small modules are provided with their core surface: `timers`
(`setTimeout`/`setInterval`/`setImmediate`), `timers/promises`, `console`
(`Console` + the console methods), `perf_hooks` (`performance`), `tty`
(`isatty`), `module` (`createRequire`/`isBuiltin`), `string_decoder`
(`StringDecoder`), `diagnostics_channel` (`channel`/`tracingChannel`), and
`util/types` (the type predicates).

`createRequire(url)` returns a `require` that resolves the modules linked into
the binary: `require("fs")` / `require("node:fs")` answer the same namespace a
static import would. A specifier that names nothing linked (an arbitrary file or
an npm package the program never imported) throws — a compiled binary has no
module loader.

`tls` and `http2` are implemented as optional **link features** backed by the
vendored mbedTLS and nghttp2 libraries: `npm run tls` fetches and builds
`runtime/lib/<os>-<arch>/{tls,nghttp2}.{a,lib}`, and the driver links them only
when the program may use them. A checkout without those archives still compiles,
but the calls report a clear runtime error until `npm run tls` has run.

## Where does a change belong?

A Node module change normally touches `src/extensions/node/<module>/` and
`runtime/ext_node/<module>/`; document it in `node/<module>.md` and, if it
changes a limitation, in the matching page under
`../../unimplemented/node/`. The compiler core does not change.
