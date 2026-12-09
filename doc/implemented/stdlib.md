# Standard library

> Part of [Implemented syntax and features](../implemented.md) · [简体中文](../zh-CN/implemented/stdlib.md)

Location: `runtime/xt_stdlib.c`, `runtime/xt_stdlib2.c`, `runtime/xt_symbol.c`,
`runtime/xt_builtins.c`, `runtime/xt_constructors.c`, `runtime/xt_io.c`,
`runtime/xt_structured_clone.c`, `runtime/xt_url.c`.

The dispatch layer is `xt_call_method` (array / string methods and function
properties on objects), `xt_math_call` (`Math.*` and constants) and the
`xt_*` entry point of each constructor. Well-known symbols and the iterator
protocol are in [Symbol](#symbol) below; collections and typed arrays have their
own pages: [Collections](./collections.md), [Typed arrays and binary data](./typed-arrays.md).

## Objects

- `Object.keys` / `values` / `entries` / `assign` / `getOwnPropertyNames` / `groupBy`, object spread `{...obj}`.
- `Object.defineProperty` / `defineProperties` / `getOwnPropertyDescriptor(s)` — data and accessor descriptors, one at a time or in bulk; the attribute flags are reported but not enforced on later writes/enumeration.
- `Object.freeze` / `is_frozen` / `from_entries`, `Object.getPrototypeOf`.
- `Object.prototype`: `hasOwnProperty` / `toString` / `valueOf` / `isPrototypeOf` / `propertyIsEnumerable` / `__proto__`; `Object.getPrototypeOf({}) === Object.prototype`.
- First-class built-in constructors (`const A = Array`, `new A(...)`, `A.isArray`, `x instanceof A`) are covered in [Codegen](./codegen.md#llvm-ir-code-generation-codegen).
- A function value's `.prototype` is created on first read (with a
  `constructor` back-reference) and shared by every closure of one declaration, so
  the ES5 pattern `function Foo() {}; Foo.prototype.bar = ...; new Foo().bar()`
  works. Function *values* are still fresh per reference (`Foo === Foo` is false).
- `Object.getOwnPropertyNames` / `Object.keys` report no own string keys for
  `Map` / `Set` / `Date` / `RegExp` / `Promise` / `Symbol` instead of reading past
  their allocation.

## `globalThis` and `Intl`

- `globalThis.x` / `global.x` read a *known* global as the bare name
  (`globalThis.fetch`, `globalThis.Deno`); any other property is an ordinary
  read on the global object, so `globalThis.missing` is `undefined` and
  `global[key] = v` round-trips.
- `globalThis` (and Node's alias `global`) is a value: one plain property bag
  shared by both spellings, so `const g = globalThis`, `globalThis.x = 1` and
  publishing state under a symbol key on `global` all work. It is not the
  runtime's scope object — a name the compiler does not resolve is `undefined`
  even when a library wrote it with `global.foo = ...`.
- `Intl.Segmenter` with `granularity: "grapheme" | "word"`; `segment(text)`
  returns an **array** of `{ segment, index, isWordLike }`. It is a documented
  approximation of UAX #29 (no ICU): graphemes are code points plus combining
  marks, variation selectors, emoji modifiers, ZWJ sequences and regional
  indicator pairs; words are runs of whitespace, word characters and punctuation.
  `resolvedOptions()` reports `{ locale: "en", granularity }`.

## Arrays

- `push` `pop` `shift` `unshift` `join` `slice` `splice` `indexOf` `lastIndexOf` `includes` `concat` `reverse` `forEach` `map` `filter` `reduce` `reduceRight` `find` `findIndex` `findLast` `findLastIndex` `some` `every` `sort` `flat` `flatMap` `fill` `copyWithin` `at` `keys` `values` `entries`
- Immutable helpers: `toReversed` / `toSorted` / `toSpliced` / `with`.
- Statics: `Array.isArray` / `of` / `from`.
- Default `sort` is stable and compares string forms, like Node; assigning `arr.length` truncates or extends the array.
- Property keys follow `ToPropertyKey`: an index reads or writes an element, while a numeric key that is not a canonical index (`arr[-1]`, `arr[1.5]`) and any non-index string key are ordinary own properties — they do not change `length`, they show up in `Object.keys` / `for...in` / `hasOwnProperty` / `in`, and `delete` removes them. jsdiff's Myers diff stores its diagonal paths as `bestPath[-1]`, so dropping those writes broke `diffLines` and `structuredPatch`.
- `flat(depth)` applies ToIntegerOrInfinity to the argument once: `flat(Infinity)` and `flat(1e100)` flatten completely, `flat()` is `flat(1)`, and `NaN` / negative depths flatten nothing.

## Numbers, BigInt and Math

- Number formatting and coercion match Node: `toFixed` / `toPrecision` / `toExponential`, hex / octal / binary parsing, and the full `+` / relational `ToPrimitive` rules. These are covered by the differential tests.
- `ToPrimitive` is the specification's algorithm and backs every implicit conversion (`+`, `-`, `*`, `/`, `%`, `**`, unary `+`/`-`, `~`, `<` / `<=` / `>` / `>=`, `==`, `Number()`, `String()`, template strings, property keys and `join`): `Symbol.toPrimitive` is called first with the hint (`valueOf` before `toString` for the number hint, the reverse for the string hint), the result must be a primitive, and converting a `Symbol` to a number throws `TypeError`. `Date` uses the exotic `default` hint, so `date + ""` is the date string while `date - 0` is the timestamp.
- `Number.prototype.toString(radix)` renders the fractional part too: `(0.5).toString(2)` is `0.1` and `(255.5).toString(16)` is `ff.8`. A radix outside 2–36 throws `RangeError`, and `toString(undefined)` uses 10.
- `BigInt` literals and values: arbitrary precision arithmetic, bitwise and shift operators, comparisons, `toString(radix)`, `BigInt()`, `BigInt.asIntN` / `BigInt.asUintN`.
- `Math`: the full function set and constants. `Math.hypot(...values)` accepts any number of arguments (ECMA-262 21.3.2.18): every argument participates, a `NaN` wins and the sum is scaled by the largest magnitude so `hypot(1e308, 1e308)` does not overflow.
- `Math.cbrt` uses the runtime's own fdlibm implementation (the version V8 ships) rather than the host libm, whose low bits vary: glibc computes `Math.cbrt(27)` as `3.0000000000000004`. Results are therefore bit-identical with Node on every host.
- `Math` call sites dispatch on the first byte of the member name before comparing the full name, so `Math.imul` / `floor` / `exp` in a numeric loop no longer pay for a linear `strcmp` chain (procedural texture and geometry code calls them hundreds of millions of times; removing the chain halved level setup on a bundled three.js page).
- `Math` is also a first-class object: `const cos = Math.cos`, `[1, 2].map(Math.max)` and `const { sqrt, PI } = Math` read members as values (`xt_math_object()` caches one native closure per function, so reads stay cheap).
- `Number` statics and `Number()` conversion; `parseInt` / `parseFloat` / `isNaN` / `isFinite`.

## JSON

- `JSON.parse` with a `reviver`; malformed input (bad numbers/strings, trailing text, missing separators) throws a catchable `SyntaxError` instead of returning `undefined`.
- `JSON.stringify` with a function or array `replacer`, `toJSON`, and `space` (number or string, clamped to 10). `toJSON` runs for every object and receives the property key (`""` at the top level, the index for an array element), before the value is inspected, so a value whose `toJSON` returns `undefined` is omitted from an object and becomes `null` in an array. `undefined` / function / symbol values follow the standard omission rules.
- Object keys are emitted in insertion order, with integer keys ordered numerically; circular references throw.
- String values and object keys share one quoting routine: `"`, `\`, the C control escapes, `\uXXXX` for the remaining C0 controls and for lone surrogates, everything else verbatim (UTF-8 for non-ASCII). A key such as `"\\a"` therefore stays `"\\\\a"` in the output, so the JSON round-trips.

## Date

- `Date` backed by `gmtime_r`; ISO 8601 parsing through `Date.parse` / `new Date(string)`. `toJSON` returns `null` for an invalid (NaN) time instead of throwing.
- `toLocaleDateString` / `toLocaleTimeString` / `toLocaleString` format the local time (`M/D/YYYY`, `h:mm:ss AM`); a small options subset (`weekday`/`year`/`month`/`day`/`hour`/`minute`/`second`/`hour12`) is honoured. `toDateString` / `toTimeString` / `toUTCString` are available too, and an invalid date formats as `Invalid Date`.

## RegExp

- `RegExp` uses the runtime's self-contained POSIX-ERE-compatible matcher (`regcomp` / `regexec` style) on every host, so results do not depend on the platform's libc. Capture groups are exposed through `exec` / `match` / `matchAll` / `replace` / `split` / `search`.
- Quantifiers include `*`, `+`, `?` and the counted forms `{n}`, `{n,}` and `{n,m}` (with a lazy `?` suffix). Malformed brace groups such as `{x}` and `{,2}` stay literal, as in JavaScript; an inverted range such as `{2,1}` is also treated as literal instead of being rejected.
- A JavaScript pattern is translated for the matcher first (`\d`/`\w`/`\s` → classes, `(?:` → a capturing group, control-character escapes → literals). Any other escape is a **literal character** and keeps its backslash, so `\[`, `\]`, `\(`, `\.`, `\+` match those characters and do not start syntax: `"x[ i ]y".replace(/\[\s*i\s*\]/g, …)` behaves like Node. three.js's `unrollLoops` depends on exactly that shape.
- `\uXXXX` and `\xHH` are decoded to their code points, both as atoms (`/\u4e2d/`) and inside classes (`/[\u0e33\u0eb3]/`). A class that contains a non-ASCII member (or a code-point range that leaves ASCII) matches that member's whole UTF-8 sequence; the engine no longer mistakes `\u0e33` for the literal letters `u`, `0`, `e`, `3`.
- Matching is byte-oriented for `.` and pure-ASCII classes, and `/g` / `/y` `lastIndex` is not honoured — see [Runtime deviations](../unimplemented/deviations.md).

## Symbol

- `Symbol(description)` primitives (`XT_OBJECT_KIND_SYMBOL`), the 13 well-known symbols (`Symbol.iterator`, `Symbol.asyncIterator`, `Symbol.match`, ...), `Symbol.for` / `Symbol.keyFor` global registry, `symbol.description` / `toString()` / `valueOf()`.
- Symbols are valid property keys (`Object.getOwnPropertySymbols`, symbol keyed `get`/`set`/`in`/`delete`), are skipped by `Object.keys` / `values` / `entries` / `for...in` / `JSON.stringify`, and print as `Symbol(desc)`.

## URL

- `URL` is implemented in `runtime/xt_url_object.c`: `new URL(input)` and
  `new URL(input, base)` (the base may be another `URL`), resolving relative
  references against a hierarchical `scheme://authority/path` base.
- A reference with **no scheme is a filesystem path**: `new URL("./model.glb")`
  resolves against the working directory and yields a `file:` URL (an explicit
  base is still honoured, so `new URL("./x", import.meta.url)` works too).
- Read-only `href`, `protocol`, `origin`, `host`, `hostname`, `port`,
  `pathname`, `search`, `hash`, `searchParams` and `toString()` / `toJSON()`;
  absolute inputs are kept as written, except that the Windows spellings of a
  `file:` URL (`file://C:/dir` and `file://C:\dir`) are canonicalized to
  `file:///C:/dir`, matching Node.
- Not a full WHATWG parser: path percent-encoding, IDNA, setters and live
  `searchParams` synchronisation are not implemented — see
  [Runtime deviations](../unimplemented/deviations.md).

## URLSearchParams

- `URLSearchParams` is implemented in `runtime/xt_url.c`. Its constructor
  accepts a query string, a record, a `URLSearchParams`, or any iterable of
  `[name, value]` pairs (an array, a `Map`, a generator, …). It is itself
  iterable (`[Symbol.iterator]`, so `[...params]`,
  `for (const [k, v] of params)` and `Object.fromEntries(params)` work).

## Errors

- The `Error` family: `Error`, `TypeError`, `RangeError`, `SyntaxError`, `ReferenceError`, `EvalError`, `URIError`, `AggregateError` — `new`, `instanceof`, `extends`, `String(err)` / `err.toString()` and `.stack`.
- `Promise.any` rejects with an `AggregateError`.
- `.stack` contains function-level frames (`at name (file:line)`), captured from the runtime shadow call stack; the exact limitations are in [Runtime deviations](../unimplemented/deviations.md).

## console

- `xt_print` / `xt_println` / `xt_console_log` / `info` / `warn` / `error`; `info` / `log` go to stdout, `warn` / `error` to stderr.
- `console` is a first-class object as well as a namespace: `const log = console.log`, `const { warn } = console`, `console.error.bind(console)` and `console.error = ...` all work, because reading `console` produces a cached object whose methods are ordinary functions (`xt_console_object`). Call sites stay direct (`console.log(...)` lowers to the runtime symbol), so the object costs nothing until a program uses it as a value.
- Node-style inspection: arrays `[ a, b ]`, objects `{ k: v }`, UTF-8-aware, with circular references marked.
- `dir` / `trace` / `assert` / `count` / `countReset` / `group` / `groupEnd` / `table` / `time` / `timeEnd` / `timeLog`.

## Global functions

- `parseInt` `parseFloat` `isNaN` `isFinite` `Number` `String` `Boolean` `encodeURI` `decodeURI` `encodeURIComponent` `decodeURIComponent`.
- `btoa` / `atob` base64 encoding and decoding (core globals; not Node-extension-only).
- `structuredClone`: arrays, objects, `Map`, `Set`, `Date`, `RegExp` and typed arrays, preserving cycles and shared references; functions, symbols, promises and generators are rejected.
- Timers, `queueMicrotask` and `performance.now` are described in [Async, promises and generators](./async.md); `fetch` in [fetch](./fetch.md).

## Global crypto

- `crypto.getRandomValues(typedArray)` fills an integer typed array (up to 65 536 bytes) from the OS CSPRNG and returns it; `crypto.randomUUID()` returns a v4 UUID string. `crypto` is also a first-class object and the methods can be detached (`const uuid = crypto.randomUUID`).
- `Math.random` draws from a xoshiro256** stream seeded from the OS CSPRNG (53 random bits), not from the C `rand()`.
- Node's `crypto.randomBytes` / `randomInt` / `randomFillSync` / `pbkdf2Sync` surface is documented in [node/crypto](../implemented/node/crypto.md).

## Proxy

`new Proxy(target, handler)` is implemented as a host view (`runtime/xt_proxy.c`):
the proxy is an object whose own property bag stays empty, so every string-keyed
lookup misses and reaches the handler.

- Traps: `get(target, key, receiver)`, `set(target, key, value, receiver)`,
  `has(target, key)`, `deleteProperty(target, key)` and `ownKeys(target)`.
  An absent trap forwards the operation to the target, so `new Proxy(obj, {})`
  behaves like `obj` (writes and deletes included).
- `Object.keys` / `JSON.stringify` / `for...in` use the `ownKeys` result; reads
  of those keys go through `get`. `typeof` is `"object"`, and the proxy inherits
  the target's prototype, so inherited methods and `instanceof` work.
- Not modelled: function targets (`apply` / `construct` traps), `Proxy.revocable`,
  the prototype and property-descriptor traps (`getPrototypeOf`,
  `setPrototypeOf`, `getOwnPropertyDescriptor`, `defineProperty`,
  `isExtensible`, …), and invariant checking (a trap may report a key the target
  does not have). The target and handler are stored as hidden symbol-keyed
  properties, so `Object.getOwnPropertySymbols(proxy)` reports them.

## Web platform globals

Implemented in `runtime/xt_web_abort.c` (aborts) and `runtime/xt_fetch/webapi.inc`
(`Headers` / `Response`, built on the `fetch` implementation):

- `AbortController` / `AbortSignal`: `abort(reason?)`, the `aborted` / `reason` /
  `onabort` accessors, `addEventListener("abort", fn[, { once }])` /
  `removeEventListener`, `throwIfAborted()`, and the statics `AbortSignal.abort()`,
  `AbortSignal.timeout(ms)` and `AbortSignal.any([...])`. The default reasons are
  `AbortError` / `TimeoutError` errors (`error.name`). `fetch` does not consume a
  signal yet, so aborting does not cancel an in-flight request.
- `Headers`: the case-insensitive map `get` / `has` / `set` / `append` / `delete`
  / `forEach` / `keys` / `values` / `entries` / `getSetCookie`, constructible from
  a plain object, an array of pairs or another `Headers`. `fetch` hands out
  `Headers` instances (`instanceof` holds).
- `Response`: `new Response(body?, init?)` with `status` / `statusText` /
  `headers`, and `text()` / `json()` / `arrayBuffer()` / `bytes()` / `clone()`.
  `arrayBuffer()` resolves to a real `ArrayBuffer`, `bytes()` to a `Uint8Array`.
- `DOMException(message?, name?)`: `name` / `message` / `code` (always `0`) and a
  real prototype, so `class X extends DOMException` works. It is not an `Error`
  subclass, matching the platform.
- `Reflect`: `get`, `set`, `has`, `deleteProperty`, `getPrototypeOf`,
  `setPrototypeOf`, `defineProperty`, `getOwnPropertyDescriptor`, `ownKeys`,
  `apply`, `construct`, `isExtensible` and `preventExtensions`, also as
  first-class values (`const { get } = Reflect`). The TUI proxy uses
  `Reflect.get` for every forwarded method call.
- `JSON`, `ArrayBuffer` and `DataView` are values too (`const s = JSON.stringify`,
  `ArrayBuffer.prototype`, `new DataView(buffer)`); `JSON` keeps its dedicated
  call lowering and also works when read as an object.
