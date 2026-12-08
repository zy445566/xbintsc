# Module system

> Part of [Implemented syntax and features](../implemented.md) · [简体中文](../zh-CN/implemented/modules.md)

Location: `src/parser/modules.ts` (syntax), `src/driver/bundler/` (module graph,
resolution and typed assets), `src/driver/frontend.ts` (`parseEntry`).

## Syntax

- `import default, { named } from "..."`, `import * as ns from "..."` (namespace imports of relative modules are lowered to a synthetic object literal; extension modules such as `path` are also supported), `import "./side-effect"`, `import type`
- `export default`, `export { a as b }`, `export *`, `export * as ns from "..."`, `export =`
- Import attributes (`with` / `assert`) on imports, re-exports and `import()`; see below

## Import attributes

- Syntax: `import x from "./x" with { type: "json" }`, the legacy
  `assert { … }` spelling, `export … from "./x" with { … }`, and
  `import("./x", { with: { … } })`. A duplicate attribute key is a parse error.
  The options object of a dynamic import is read at build time.
- The `type` value selects the module loader and the extension probed when the
  specifier has none — `import config from "./config" with { type: "json" }`
  loads `config.json` even when a `config.ts` sibling exists.

| `type` | Default export | Extensions probed for an extension-less specifier |
| --- | --- | --- |
| `json` | the parsed JSON value | `.json` |
| `text` | the file's text as a `string` | `.txt`, `.text`, `.md`, `.html`, `.htm`, `.css`, `.svg`, `.xml`, `.csv`, `.log` |
| `css` | the stylesheet text as a `string` | `.css` |
| `bytes` | the file's bytes as a `Uint8Array` | `.bin`, `.dat`, `.wasm` |
| `wasm` | the binary as a `Uint8Array` | `.wasm` |

- The file is embedded in the executable; nothing is read from disk at run time.
- `.json` and `.wasm` imports also work without an attribute (the extension
  decides). An explicit `type` wins over an extension asset loader, so
  `"./page.html" with { type: "text" }` embeds the page source instead of the
  gui HTML module.
- One file is one module: importing it as JSON in one place and as text in
  another is an error. An unknown `type` value is an error naming the supported
  set; attribute names other than `type` are ignored.
- `css` yields the stylesheet text. xbintsc has no `CSSStyleSheet`, so it does
  not construct one (see [Unimplemented: module system](../unimplemented/modules.md)).

## Runtime semantics

- The **runtime semantics** of `import` / `export` are handled at the driver layer by `src/driver/modules.ts`: it recursively resolves relative dependencies *and* bare `node_modules` packages (following `exports` / `module` / `main` and package subpaths), renames top-level symbols with a per-module prefix, rewrites references, merges into a single file and rebinds.
- Packages may be ESM or CommonJS: a CommonJS file under `node_modules` gets a synthetic `module`/`exports` pair, its `require` calls are lowered to the bundled dependency's exports, and its statically-detected exports are exposed to ESM importers. `require()` outside `node_modules` is still rejected with a hint to use `import`. Circular dependencies error out.
- A `.js`-family specifier resolves to its `.ts` source, and TypeScript suffixes are preferred over JavaScript siblings when the specifier omits the extension; plain `.js` / `.jsx` / `.mjs` / `.cjs` sources are bundled directly.
- Imported bindings and namespace members are snapshots at module-evaluation time (no live bindings) — see [Unimplemented: module system](../unimplemented/modules.md).
- Type-only imports and re-exports (`import type { T } from "..."`, `import { type T } from "..."`, `export type { T } from "..."`) are erased. They are **not** module edges: the target is not loaded or bundled, and a type-only cycle between modules is not a circular dependency. Use a side-effect import (`import "./mod"`) when a module must be evaluated without binding a name.

## Deferred evaluation

- The `gui` `.html` asset loader marks relative imports of an inline `<script>`
  body or a `<script src>` file with a synthetic `__xt_deferred_module` binding.
  The bundler then wraps that module and its local import graph in functions that
  return their exports, and the generated script calls them after `loadHTML`
  (`__xt_defer` memoises each module). This matches a browser module script,
  where the graph is evaluated once the document exists.
- Both script forms are split the same way: top-level `import`/`export … from`
  statements are hoisted into the generated module and `export` modifiers are
  stripped, so a bare or `node:` specifier links like any ordinary module import.
- Modules also reachable through a normal (non-marker) import stay eager and get
  a thin wrapper over their already-initialised exports.
- Two triggers share that machinery. An HTML page's `<script src>` (or inline
  script) imports are marked with `__xt_deferred_module`, and the generated
  script calls the marker when the engine runs it after `loadHTML`; a literal
  `import("…")` calls the same wrapper at the import site. Both evaluate the
  module once (`__xt_defer` memoises by module id) and both see identical
  wrapper semantics — hoisted functions, `export * as` bindings and cycles
  behave the same in either. Both calls end up in the same runtime helper
  (`xt_defer_module`, the bundler emits it as a bare global call), so the only
  difference is *who* triggers the evaluation; the engine decides the moment for
  a script, the program for `import("…")`.
- The wrapper body is synchronous: top-level `await` inside a deferred script
  module is not supported.
- Function declarations and the bindings of simple top-level `const`/`let`/`var`
  declarations are *hoisted* out of the wrapper, and a wrapper assigns their
  values in source order. That is what lets a module cycle call a dependency's
  function before either body has run (an import of such a function refers to it
  directly instead of copying it into an alias). Modules with destructuring, a
  `class` or an `enum` at the top level keep every declaration inside the
  wrapper, so a cycle that calls *their* functions still sees `undefined`.

## import.meta

- `import.meta.url` / `.dirname` / `.filename`, resolved from the running executable's path.
- `import.meta` is also an object value: `const meta = import.meta` and
  `import.meta?.build` read the same stable object, so optional chaining on the
  namespace (and on `.build`) behaves like it does under Node.
- `import.meta.build` — the compiler that produced this executable:
  `{ compiler: "xbintsc", version, target }`, where `target` is
  `<platform>-<arch>` (for example `win32-x64`). The generator stamps both
  values into the binary at build time and never reads the environment, so the
  same source built by the same compiler version stays reproducible. Under Node
  or another toolchain the property is `undefined`, which makes it a safe
  "was this compiled by xbintsc?" probe:
  `if (import.meta.build?.compiler === "xbintsc") { ... }`.

## Dynamic `import()`

- A *literal* specifier is a static edge: the module is bundled and the call resolves to its namespace object.
- A *computed* specifier cannot be loaded at run time (a compiled binary has no module loader), but the modules linked into the build are known: `import(<expression>)` resolves to the namespace of any enabled extension module, accepting both its bare and its `node:`-prefixed name — `const fs = await import("node:" + "fs")`. Any other specifier rejects with an error that names it.

## Extension modules

- Extension modules (such as `fs`) are importable by bare or `node:`-prefixed specifier and resolve to their runtime entries; see [Extensions](./extensions.md).
