# Language support: what compiles, what behaves differently

xbintsc compiles a **practical subset** of TypeScript. Use this page to decide
what you can write; follow the links for exact wording.

Canonical detail (always current, much longer):

- [../implemented.md](../implemented.md) — everything that works, by compiler stage
- [../unimplemented.md](../unimplemented.md) — unsupported syntax and deviations, one page per area
- [../implemented/node.md](../implemented/node.md) / [../unimplemented/node.md](../unimplemented/node.md) — the Node extension

> Chinese: [../zh-CN/implemented.md](../zh-CN/implemented.md), [../zh-CN/unimplemented.md](../zh-CN/unimplemented.md)

## Legend

| Mark | Meaning |
| --- | --- |
| ✅ | Works as in Node/TypeScript |
| ⚠️ | Works but deviates from the standard |
| 🚫 | Rejected — parse error or `UnsupportedFeature` |
| — | Parsed and erased, with no runtime effect |

## Statements and declarations

| Feature | Status | Notes |
| --- | --- | --- |
| `var` / `let` / `const`, blocks, `if`, `for`, `for...of`, `for...in`, `while`, `do...while` | ✅ | `for...in` enumerates own keys only (no prototype chain) |
| `switch`, `break`, `continue`, labels | ✅ | labeled `break`/`continue` included |
| `try` / `catch` / `finally`, `throw` | ✅ | `finally` runs on early `return`/`break`/`continue` |
| `function`, arrow functions, default/rest parameters | ✅ | |
| `return`, `throw` as expressions' operands | ✅ | |
| `namespace` / `module` declaration | 🚫 | parse ✓, codegen ✗ |
| `with`, `debugger` | 🚫 | not supported |
| Top-level `await` | ⚠️ | works by blocking on the event loop until the promise settles (it does not yield the module body like an ES module); prefer wrapping it in an `async` function |

## Expressions and operators

| Feature | Status | Notes |
| --- | --- | --- |
| Arithmetic, bitwise, logical, comparison, assignment operators | ✅ | ES `ToPrimitive` / `+` coercion match Node |
| `===` / `!==` / `==` / `!=` | ✅ | loose equality matches Node |
| Optional chaining `?.`, nullish `??`, logical assignment `??=` | ✅ | whole-chain short-circuit implemented |
| Template literals, tagged templates | ✅ | tagged templates have `raw` + `String.raw` |
| Spread / rest in calls, arrays and object literals | ✅ | |
| Destructuring (bindings, parameters, nested) | ✅ | defaults + rest supported |
| `delete`, `in`, `instanceof`, `typeof` | ✅ | |
| Comma operator, `void` | ✅ | |
| `new.target` | 🚫 | parsed, then rejected with a clear `UnsupportedFeature` |
| `import.meta` | ✅ | `url`, `dirname`, `filename` (resolved from the executable path); `build` = `{ compiler: "xbintsc", version, target }` |
| `super` | ✅ | `super()` and `super.x` resolve from the class being defined, so any inheritance depth works |

## Functions, classes, objects

| Feature | Status | Notes |
| --- | --- | --- |
| Closures (capture by reference through boxes) | ✅ | one ABI for direct and closure calls; function *declarations* capture too, so a named function can read and update outer state |
| `this`, method calls, arrow lexical `this` | ✅ | arrow functions get their own `arguments`, unlike JS |
| `call` / `apply` / `bind`, `fn.name` / `fn.length` | ✅ | a bound closure does not track partial-argument `length` |
| First-class built-in methods (`arr.map` as a value) | ✅ | exposed as *unbound* method values; a detached call throws like JS |
| `fn.toString()` | ⚠️ | returns `function name() { [native code] }`, not the source text |
| Classes: fields, methods, statics, `static { ... }` blocks, getters/setters, `extends`/`super`, `instanceof` | ✅ | a static block is compiled as a static method called at class-definition time |
| Constructor parameter properties `constructor(public x: T)` | ✅ | |
| `#private` fields / methods / statics | ⚠️ | stored under a literal `#x` key; no access enforcement; parent/child name collisions may alias |
| `enum` / `const enum` | ✅ | forward + reverse mapping |
| `private` / `protected` / `public` / `readonly` / `abstract` / `implements` / `override` | — | erased, no access control |
| Generators `function*`, `yield`, `yield*` | ✅ | sync and `async function*`; `for await...of` and `Symbol.asyncIterator` | A bare `yield` (no operand, e.g. `yield, next())`) yields `undefined` |
| `arguments` object | ✅ | implicit; arrows see their own parameters |
| Argument-count validation | ⚠️ | direct calls to locally visible functions / `const` arrows are checked (`TS4004`); methods, imports, spread arguments and reassigned bindings are not. `--no-check` disables |

## Async, Promises, event loop

| Feature | Status | Notes |
| --- | --- | --- |
| `async` / `await`, `Promise`, `Promise.all` | ✅ | real suspension: an `async` body runs on a stackful coroutine, and awaiting a **pending** promise pauses it until the promise settles. Every `await` yields once, so a settled value or non-promise is queued as a microtask like Node |
| Unhandled rejections | ✅ | fatal, like Node's default: printed as `Unhandled promise rejection` on stderr once the event loop drains, then exit status 1. A `.catch`, a `try` around an `await`, or a handler attached later from a timer all count as handled |
| `setTimeout` and callbacks | ✅ | timers run on the core event loop; `await new Promise(r => setTimeout(r, ms))` works |
| `queueMicrotask` / `setImmediate` / `performance.now` | ✅ | microtasks share the promise FIFO queue; `setImmediate` is a zero-delay timer with numeric ids; `performance.now` is monotonic fractional milliseconds |
| Sockets / servers (`http`, `net`, `dgram`) | ✅ | callbacks run on the event loop and can settle a promise you await (`net` / `http` examples included in the tests) |
| `fs/promises` | ✅ | file, directory and `FileHandle` operations run on the async I/O worker pool and settle on the reactor, so timers and sockets keep running while they wait |
| Global `fetch` | ✅ | HTTP/1.1 client whose connect/send/receive runs on the same worker pool; `await fetch(...)` yields and redirects are followed on the reactor. `http://` and `https://` (the optional `tls` link feature, mbedTLS; selected by an `https://` literal or `--feature tls`); the body is buffered before resolving |
| Web Streams | ✅ | `ReadableStream` / `WritableStream` / `TransformStream`, default readers/writers, controllers, queuing strategies, `tee`, `pipeTo`/`pipeThrough`, async iteration, `ReadableStream.from` and text encoder/decoder streams. `start`/`pull`/`write`/`flush` may return promises. No BYOB byte streams or compression streams; `node:stream/web` re-exports the same classes |
| Worker threads / Web Worker | ⚠️ | process-isolated workers: `node:worker_threads` and the `webworker` extension share a loopback control socket, two-way `postMessage` with structured clone, `MessageChannel`, `terminate()`. No real threads, no port transfer; the worker script is the current binary (`import.meta.filename` plus `isMainThread`) |
| `async` generators | ✅ | suspend at `await` and `yield`; every `.next()` returns a promise; `for await...of` supported |

## Types: structurally checked, then erased

The default [semantic checker](../implemented/checker.md) resolves a small
structural subset of TypeScript types and checks it; code generation then
erases all type syntax. The checker catches:

| Construct | Status |
| --- | --- |
| Type annotations, interfaces, type aliases, object/array/function types | ✅ parsed and structurally checked, then erased |
| Assignability of initializers, assignments, returns and arguments | ✅ definite mismatches only (`TS4001`); no full inference |
| Property existence on `const` literals / class instances / interfaces | ✅ checked by default; dynamic shapes are left alone (`TS4003`) |
| Calling a definitely non-callable value | ✅ (`TS4002`) |
| Unresolved names (`TS3002`), same-scope redeclarations (`TS3001`), call arity (`TS4004`) | ✅ checked by default; `--no-check` disables everything |
| Simple generics (`T`, `T[]`, explicit type arguments) | ✅ inferred at the call site |
| Flow narrowing (`typeof`, `!== null`, `instanceof`, truthiness) | ✅ inside `if`/`else` and conditional expressions |
| `const` type parameters, mapped-type `readonly`/`+`/`-` modifiers, `as` key remapping, named tuple members | ✅ parsed, then erased (type-only) |
| Generic constraints, mapped/conditional types, overloads, full inference | 🚫 resolve to `any` |
| Strict-null and excess-property checks | 🚫 |
| `as`, `satisfies`, non-null `!` | — erased assertions, not validated |

`const x: number = "hello"` is now a compile error (`TS4001`). The checker is
deliberately conservative: anything it cannot model is `any`, so an unsupported
construct can hide a bug but never reject working code.

## Standard library

Implemented: `Math`, `JSON`, `Date`, `RegExp`, `Map`, `Set`, `WeakMap`/`WeakSet`/`WeakRef`/`FinalizationRegistry`,
`Symbol`, `Error` family, `BigInt`, `Array`/`String`/`Number`/`Object` methods,
typed arrays, `String.prototype.match`/`matchAll`/`split`/`replace` with capture groups,
`String.prototype.normalize` (`NFC`/`NFD`/`NFKC`/`NFKD`, optional `unicode`
feature) and
the `*`/`+`/`?`/`{n,m}` regex quantifiers,
immutable array helpers (`toReversed`, `toSorted`, `toSpliced`, `with`), global
URI functions, first-class built-in constructors (`const A = Array; new A(...)`,
`A.isArray`, `x instanceof A`) and `Object.prototype`
(`Object.getPrototypeOf({}) === Object.prototype`). `Math` is a first-class
object as well as a namespace (`const cos = Math.cos`, `const { sqrt, PI } =
Math`), and `Object.defineProperties` installs several descriptors at once.

| Missing or different | Status |
| --- | --- |
| `structuredClone` | ✅ arrays, objects, Map, Set, Date, RegExp and typed arrays |
| `Error.stack` capture | ⚠️ function-level frames (name/file/line), no columns; generator bodies are omitted |
| Global RegExp `lastIndex` | ⚠️ `test`/`exec` ignore it for `/g` and `/y` |
| `FinalizationRegistry` callbacks | ⚠️ `register`/`unregister`/`cleanupSome` exist, but the callback never runs (the stop-the-world collector cannot re-enter allocation) |
| Sparse array holes, array out-of-bounds | ⚠️ holes are not tracked distinctly; out-of-bounds reads give `undefined` |

See [Unimplemented: standard library](../unimplemented/stdlib.md) for the full list.

## WebAssembly

`WebAssembly.validate`, `compile`, `instantiate`, `Module`, `Instance`, exported
functions/memories and JS function imports are backed by the vendored **wasm3**
interpreter (the optional `wasm` link feature, selected automatically when the
program mentions `WebAssembly`; `--feature wasm` forces it). `i64` values are
BigInt, and `import bytes from "./x.wasm"` (or `with { type: "wasm" }`) embeds
a module as a `Uint8Array`.
Exported tables/globals and non-function imports are not wrapped yet; see
[Implemented: WebAssembly](../implemented/wasm.md) and
[Unimplemented: WebAssembly](../unimplemented/wasm.md).

## Modules

| Feature | Status | Notes |
| --- | --- | --- |
| ESM `import` / `export` | ✅ | |
| Relative multi-file bundling | ✅ | a `./helper.js` specifier resolves to `helper.ts` |
| Import attributes (`with` / `assert`) | ✅ | `type: "json" \| "text" \| "css" \| "bytes" \| "wasm"` on imports, re-exports and `import()`; the type picks the loader and the extension probed for an extension-less specifier (`./config` + `type: "json"` loads `config.json`). Unknown types are an error |
| `import * as ns`, default and named imports | ✅ | |
| Node built-in modules | ✅ | only with `--ext node` — see [extensions.md](./extensions.md) |
| Bare third-party npm packages | ⚠️ | resolved from `node_modules` and bundled as source (ESM and CommonJS); no runtime lookup, circular dependencies rejected |
| `require()` / CommonJS | ⚠️ | rejected in your own source with a hint to use `import`; CommonJS packages inside `node_modules` are bundled |
| Circular dependencies | 🚫 | value imports only; `import type` / `export type` are erased and never form an edge |
| Live bindings | ⚠️ | imports and namespace members are snapshots |
| `__dirname`, `__filename` | 🚫 | use `import.meta.dirname` / `import.meta.filename` |

## Strings, numbers, memory

| Item | Behaviour |
| --- | --- |
| `String.prototype.length` | ✅ UTF-16 code units (`"中文😀".length === 4`); indexing, `slice`, `indexOf`, `split`, `padStart` and `codePointAt` use the same model. Storage stays UTF-8 |
| RegExp Unicode matching | ⚠️ the engine is byte-oriented: a literal `中` still matches, but `.` and character classes consume one byte per repetition, and `\d`/`\w` stay ASCII. Match offsets (`match.index`, `search`, replacement callbacks) are reported in UTF-16 code units |
| Number formatting and coercion | ✅ matches Node (`toFixed`, `toPrecision`, hex/octal/binary parsing) |
| `BigInt` | ✅ implemented |
| Garbage collection | ✅ non-moving mark-sweep; explicit roots plus a conservative C-stack scan; single-threaded and stop-the-world. WeakMap/WeakSet keys use an ephemeron fixed point and WeakRef targets are cleared when unreachable; a stale conservative stack word can delay clearing |
| Threads | 🚫 no OS threads; workers (`node:worker_threads` and the `webworker` extension) are separate processes with copied messages |

## Platform

Builds target macOS, Linux and Windows on x64 and arm64. On Windows the target
is the **MSVC ABI**, so the compiler must be an MSVC-targeting clang (the LLVM
bundled with Visual Studio works) — see
[../requirements.md](../requirements.md). clang **16 or newer** is required.

## Before you write a large program

1. Skim the table for the features you plan to use; open
   [../unimplemented.md](../unimplemented.md) for anything marked ⚠️ or 🚫.
2. Prototype with `xbintsc emit app.ts` — the cheapest way to learn whether a
   construct is supported, since it needs no clang.
3. Run the real thing with `xbintsc run app.ts`. If a build fails, go to
   [troubleshooting.md](./troubleshooting.md).
4. When exact Node behaviour matters, run the same program under Node and
   compare output; the project's own test suite does this differential check.

