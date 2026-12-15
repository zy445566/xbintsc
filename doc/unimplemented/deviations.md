# Runtime deviations

> Part of [Unimplemented syntax and features](../unimplemented.md) · [简体中文](../zh-CN/unimplemented/deviations.md)

These features **compile and run**, but the result does not fully match ECMAScript:

| Item | Deviation |
| --- | --- |
| RegExp byte-oriented matching | The engine matches UTF-8 bytes: literal multi-byte text, `\uXXXX`/`\xHH` atoms and non-ASCII class members consume a whole code point, but `.` consumes one byte per repetition and ASCII classes (`\d` / `\w`) stay ASCII. Offsets returned by `exec` / `search` / replacement callbacks are converted to UTF-16 code units |
| Global RegExp `lastIndex` | `test` / `exec` do not advance or honour a caller-set `lastIndex` for `/g` / `/y` regexes |
| Unicode property escapes | `\p{...}` / `\P{...}` are treated as literal characters (`\p{P}` matches the text `p{P}`), not as Unicode classes |
| `URL` parser | Read-only WHATWG subset: no path percent-encoding, IDNA, setters or live `searchParams`; a reference with no scheme resolves against the working directory as a `file:` URL |
| First-class built-in methods | Implemented as unbound method values (see [Functions](./functions.md)); `fn.toString()` returns a placeholder rather than source text |
| `Date.prototype.toString()` | Returns the ISO 8601 form (`toISOString()`) instead of Node's local-time form `Thu Jan 01 1970 08:00:00 GMT+0800 (China Standard Time)`. `toDateString` / `toTimeString` / `toUTCString` / `toLocale*` produce Node-compatible output, so the local-time shape is reachable by composing them |
| `Number.prototype.toString(radix)` fraction digits | Correct and exact for power-of-two radices (identical to Node); for other radices the digits stop once they round-trip (half an ULP) but are *truncated*, not rounded, so a value where Node prints its shortest rounded form can print up to a few extra digits (e.g. `(0.7071).toString(3)`) |
| `Function(...)` / `new Function(...)` | Throws, because xbintsc has no dynamic code evaluation. Feature detection written as `try { new Function("...")() } catch {}` takes its non-eval path, as in a CSP-restricted environment; previously it silently produced an empty function |
| `for...in` | Enumerates own keys of objects / arrays / strings; does not include prototype-chain properties |
| Array out-of-bounds / sparse | Out-of-bounds access returns `undefined`; assigning `arr.length` truncates / extends, but sparse holes are not tracked distinctly (a hole reads as `undefined` and `0 in sparseArray` reports `true`). Non-index keys such as `arr[-1]` are ordinary own properties, as in ECMAScript |
| Memory management | Non-moving mark-sweep collector behind `xt_alloc`: explicit roots, subsystem root providers and a conservative C-stack scan. Single-threaded and stop-the-world; no moving/compaction or generational mode |
| Function `arity` / argument count | Direct calls to a locally visible function are checked by the default [semantic checker](../implemented/checker.md) (`TS4004`); calls through properties, imports, spread arguments or a reassigned binding are not. `fn.length` reports the declared arity |
| `async` / `await` | Real suspension on a stackful coroutine; `await` always queues a microtask (non-promises and already-settled promises included), so interleaving with pending `.then` callbacks matches the specification. Top-level `await` blocks on the event loop rather than yielding the module body. `fs/promises` and `fetch` offload their blocking work to a worker pool (four by default, `UV_THREADPOOL_SIZE` configurable) and settle on the reactor. Async generators suspend at both `await` and `yield`; `for await...of` awaits one step per iteration |
| Promise combinator settlement | `race` / `any` await the entries in iteration order rather than settling with whichever entry settles first, so `race([slow, fast])` resolves with `slow`. `allSettled` records a still-pending entry itself as its `value` / `reason` instead of waiting for it. A pending entry that rejects inside `all` / `race` throws out of the call rather than rejecting the returned promise |
| Unhandled rejections | Reported when the program ends rather than at the end of the tick: a rejection no handler observed is printed and makes the process exit 1 once the event loop drains, so a long-running process (a server) keeps running until it exits, and a handler attached later still suppresses the report. Node raises the fatal error right after the microtask queue drains |
| Async generator cleanup | `for await...of` does not call the iterator's `return()` when the loop exits early. `yield*` inside an async generator awaits async iterables as well as synchronous ones. `.return()` at a suspended `yield` completes without running `finally` (the same limitation as synchronous generators) |
| `super` | `super.x` / `super[x]` read from the parent holder of the class whose body is running (in an instance method: the parent prototype; in a `static` method or static block: the parent constructor), so any inheritance depth is correct |
| `Error.stack` | Function-level frames only: each frame is `at name (file:line)` with the function's declaration line (updated to the construction line for the innermost frame); no column numbers and no frames for generator / `async` bodies (they switch stacks) |
| Module live bindings | Namespace imports and imported bindings are snapshots (see [Module system](./modules.md)) |
| `import.meta` | ✓ `import.meta.url` / `.dirname` / `.filename`, resolved from the executable path; `.build` reports `{ compiler: "xbintsc", version, target }` |
| Workers | A worker is a separate **process**, not a thread: values are structured-cloned and never shared, `postMessage` transfer lists copy, and the worker script is the current binary (`import.meta.filename` plus `isMainThread`) |

> Number formatting, loose equality, `+` / relational `ToPrimitive`, whole-chain
> optional chaining, `finally` on early exit and object-key ordering have all
> been brought in line with Node and are covered by the differential tests, so
> they are no longer listed as deviations.
