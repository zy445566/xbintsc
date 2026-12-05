# Contributing to the compiler

Use this page after [../AGENTS.md](../../AGENTS.md), which covers the layout, the
build gate and the rules. This one covers the workflow details that are easy to
get wrong.

## Set up

```bash
npm install
npm run vendor           # fetch the pinned stb/NanoSVG/miniz/SQLite/wasm3/utf8proc sources into vendor/
npm run typecheck        # tsc --noEmit
npm run lint             # eslint + the 600-line file budget
npm test                 # unit + end-to-end
```

`vendor/` is not committed: `npm run vendor` fetches each package at an
immutable pinned revision and verifies its SHA-256 (`npm test` runs it through
`pretest`). Only the `gui` build and programs that use `storage`, `compression`,
`wasm` or `String.prototype.normalize` (the `unicode` feature) need the files.

Suites that compile one of those trees declare it
(`describeE2E(..., { requiresVendor: "utf8proc" })`, or
`diff(name, source, { requiresVendor: "utf8proc" })` for one differential case)
and skip with a warning when the checkout has not fetched it, so `npx vitest run`
in a bare clone reports skips instead of "sources are missing" failures.

Node.js ≥ 22 is required to run the compiler from source, and a **clang 16+**
toolchain is required for anything that links a binary (see
[troubleshooting.md](./troubleshooting.md)). `xbintsc emit` needs neither clang
nor the runtime library, which makes it the fastest inner loop.

Optional: install the repository hook with `git config core.hooksPath .githooks`.
It bumps the patch version **only on `main`/`master`** — `package.json`,
`package-lock.json` and `src/driver/version.ts` together. Feature branches never
touch those files, which is what keeps two feature branches from conflicting on
the version lines; do not bump the version on a feature branch. Release tags are
created by `release.yml`, never by the hook.

## The test suites

| Command | Scope |
| --- | --- |
| `npm test` | everything: per-module unit tests plus `tests/e2e` |
| `npm run test:e2e` | only the compile-and-run tests |
| `npm run test:watch` | vitest in watch mode |
| `npm run coverage` | V8 coverage of the TypeScript compiler (`src/`) |
| `npm run coverage:runtime` | LLVM coverage of the C runtime (`runtime/`) |
| `npm run bench` | build and time the fixed benchmark suite (optionally vs Node) |

Unit tests live one directory per module under `tests/` (`lexer`, `parser`,
`binder`, `checker`, `codegen`, `driver`, `extensions`, `cli`, `conformance`,
`e2e`) and mirror the source tree. Edge-case tests belong next to the module they
cover.

`tests/e2e/` compiles real programs and runs the resulting binaries, including a
**differential harness** (`tests/e2e/differential-*.test.ts`) that executes the
same source through both xbintsc and Node and compares output byte-for-byte. That
harness is the strongest tool in the repository: when you touch semantics, add a
case there rather than asserting a hand-written expected string. Tests that need
clang skip themselves when it is unavailable (`hasClang()` in
[tests/helpers.ts](../../tests/helpers.ts)) — do not turn that into a silent
pass.

`tests/conformance/` is the executable definition of the supported subset. It
runs unmodified test262 files from a pinned checkout (see
[`tests/conformance/test262/SOURCE.md`](../../tests/conformance/test262/SOURCE.md)).
When a feature becomes usable, copy a test262 case that exercises it and add a
supported entry; when you document a boundary, pin a valid test262 case that
xbintsc still rejects with its diagnostic code. Then run `npm run docs:matrix`
to regenerate [the support matrix](../../support-matrix.md); a test fails when
the committed table is stale.

### Keeping tests portable

The suite runs natively on Linux, macOS and Windows (x64 and arm64), so a test
that passes on one host must pass on all of them. Three rules cover every
difference the compiler intentionally has:

- **Text is LF.** `.gitattributes` checks every text file out with LF, and
  `.editorconfig` makes editors write LF by default. Read repository files
  through `readTextFile()` in [tests/platform.ts](../../tests/platform.ts),
  which also normalises a stale CRLF checkout; never compare a generated
  document against a raw `readFileSync(..., "utf8")` copy. `runProgram()`
  normalises captured stdout/stderr too, so a CRLF from a child process cannot
  fail a comparison; pass `raw: true` when a case pins exact bytes (the UTF-8
  output tests do).
- **Paths are built, not spelled.** Use `node:path` (`join`, `resolve`,
  `relative`) for native expectations. The compiler emits `/` in its
  host-independent artifacts (LLVM IR, cache manifests, fingerprints and the
  `path` module); `toPosixPath()` converts a temp directory or a
  `fileURLToPath()` result to that form when asserting on one. On the compiler
  side that representation lives in
  [src/canonical.ts](../../src/canonical.ts) (`ARTIFACT_PATH_SEPARATOR`,
  `ARTIFACT_LINE_ENDING`, `artifactPath()`), mirrored by `XT_ARTIFACT_PATH_SEPARATOR` in
  [runtime/rt.h](../../runtime/rt.h) — do not spell `"/"` or `"\n"` in code
  that emits an artifact.
- **Native output stays native.** Diagnostics print the path the driver
  resolved, so a Windows diagnostic contains `\`; stack frames are part of the
  emitted artifact and use the canonical `/`. Assert both structurally
  (`toContain("helper.ts:1:")`, `includes("at inner")`) or against a
  `node:path`-built value, never against a hardcoded `/` or `\`.

Do not normalise arbitrary program output: a backslash there can be an escape
sequence, JSON, or a Windows path the program printed on purpose. A genuinely
platform-specific feature (drive letters, `os.platform()`, timers, fonts) is
gated with `it.runIf(...)`/`it.skipIf(...)` so the skip is visible instead of
being hidden by a broad string replacement.

`tests/platform.test.ts` enforces both ends: the `.gitattributes` policy and an
LF working tree. If it reports CRLF on a Windows checkout, renormalise once —
**only in a clean checkout**, because `git checkout -- .` discards local edits:

```bash
git stash         # or commit your work first
git add --renormalize .
git checkout -- .
git stash pop
```

## Two invariants you must not break

### 1. The self-hosting fixpoint

CI (`self-host` job in [.github/workflows/ci.yml](../../.github/workflows/ci.yml))
compiles the compiler with itself and requires the emitted IR to be identical
across generations:

```
source --emit--> ref.ll
source --build--> gen1 binary
gen1 --emit--> gen2.ll      # must equal ref.ll
gen1 --build--> gen2 binary
gen2 --emit--> gen3.ll      # must equal ref.ll
```

By consequence: **any change that alters emitted IR must still be reproducible by
the compiler being changed**, and the IR must be byte-for-byte deterministic —
iteration order, generated symbol names and numbering included. Never introduce
nondeterminism (a `Map`/`Set` iteration over insertion-ordered data you did not
control, a timestamp, a filesystem-order dependency) into codegen.

A second consequence is the string model: the compiler's own source text has to
mean the same thing in every generation. A compiled string stores UTF-8 bytes
but indexes them in UTF-16 code units, so the self-hosted `readFileSync`
(`--ext node`) hands the scanner a byte string (one byte per code unit, all
`<= 0xFF`), while Node hands it the same file already decoded — read source
files through `readSourceText` ([src/diagnostics/source-text.ts](../../src/diagnostics/source-text.ts)),
which keeps the file's bytes, and pass only host-decoded text (a
`compileString` argument, a test fixture) to `sourceTextBytes`. Never assume a
code unit is a byte or a character: a Latin-1-range character such as `é` is
one code unit either way, so a "looks like text" heuristic silently emits the
raw byte. Getting this wrong shows up as a non-ASCII literal (`—` in a hint
string) coming out re-encoded in `gen2.ll`, which is why the emitted IR is
compared byte-for-byte rather than line-by-line.

Verify locally:

```bash
npx tsx src/cli/main.ts emit src/cli/main.ts --ext node > scratch/ref.ll
npx tsx src/cli/main.ts build src/cli/main.ts --ext node --no-feature all --out scratch/self --force
./scratch/self/main emit src/cli/main.ts --ext node > scratch/gen2.ll   # .exe on Windows
diff scratch/ref.ll scratch/gen2.ll
```

`--no-feature all` is part of the command: the compiler bundles the TypeScript
surface of every extension, so the usage scan sees names such as `localStorage`
and `TLSSocket` and would otherwise link SQLite/mbedTLS/miniz/wasm3 into the
compiler. It never uses those runtimes itself — it compiles them into the
programs it builds — so leaving them out also means the self-host job needs
neither `vendor/` nor the optional TLS/HTTP2 archives.

### 2. The runtime ABI and value model

- Every compiled function uses
  `xt_value fn(xt_value env, int32_t argc, xt_value *argv)` — direct calls and
  closure calls share this one path, and `env` threads captured variables
  through boxes.
- Every value is a single 64-bit word: doubles unboxed, everything else a tagged
  pointer (16-bit tag + 48-bit payload). The representation is defined **once**
  in [../../src/codegen/values.ts](../../src/codegen/values.ts) and
  [../../runtime/rt.h](../../runtime/rt.h); change both together or not at all.
- Awkward JS semantics (`+` coercion, relational comparison, property access,
  inspection) are delegated to `@xt_*` runtime calls. Numeric arithmetic and
  comparison are the exception: codegen inlines the two-double fast path
  (`src/codegen/generator/numeric.ts`) and calls the runtime for everything else.
- String literals are interned: each distinct literal is materialised once in
  `main`, stored in a GC-rooted global, and loaded at each use. Property names
  therefore never allocate per access.
- The GC is a non-moving mark-sweep collector: new heap objects go through
  `xt_alloc`, and a value must be reachable from an explicit root slot, a
  registered root provider (the event loop, the microtask queue, the async I/O
  job roots) or the
  conservative C-stack scan while it is live. A value held only in a C local that
  is not on the scanned stack is a bug.

## Changing the runtime

`runtime/` is C, split by function across translation units (`xt_alloc.c`,
`xt_values.c`, `xt_containers.c`, `xt_stdlib.c`, …) sharing
`runtime/rt_internal.h`. The runtime must be rebuilt for C changes to take
effect:

```bash
npm run vendor             # fetch the pinned vendored sources -> vendor/
npm run runtime            # tsx scripts/build-runtime.ts -> runtime/lib/<os>-<arch>/
npm run runtime:clean      # drop build/runtime-obj and runtime/lib
npm run package-platform   # pack the host archives -> dist/npm-platform/*.tgz
npm run tls                # build the optional mbedTLS/nghttp2 feature archives
```

`npm run tls` fetches the pinned mbedTLS and nghttp2 releases into `vendor/`
(gitignored, like `gui`/`media`) and writes `tls`/`nghttp2` into
`runtime/lib/<os>-<arch>/`. The `tls`/`http2`/https-fetch e2e suites skip when
those archives are missing, so run it once before `npm test` when touching
TLS or HTTP/2.

`package-platform` produces the optional `@xbintsc/<os>-<arch>` npm package; CI
uploads it for every host and `release.yml` publishes it before `xbintsc`. Before
publishing, `npm run verify:platform` (`scripts/verify-platform-package.ts`)
checks every staged tarball: its manifest must name that host and the release
version, and it must carry the `core` and `ext_node` runtime archives. Keep that
check in Node rather than a `tar -tf … | grep -q …` shell pipeline — under
`set -o pipefail`, `grep -q` exiting on its first match SIGPIPEs `tar` while it
is still decompressing the archives that follow `core.a`, which reports a good
tarball as broken.

Add a new C file only together with the place that lists the runtime sources
(`RUNTIME_SOURCES` in [../../src/driver/runtime-objects.ts](../../src/driver/runtime-objects.ts)),
because that list decides what gets compiled and linked. Extension C sources are
declared by the extension itself.

## Adding or extending an extension

An extension is a plain object ([../../src/extensions/registry.ts](../../src/extensions/registry.ts))
contributing `runtimeSources()`, `modules()` / `builtins()`, and optionally
`nativeObjects()` or `assetLoaders()`. The Node extension is one folder per
module, pairing its TypeScript exports with the C sources that implement them:

```
src/extensions/node/fs/index.ts        runtime/ext_node/fs/read_file.c
```

Adding a Node module therefore means dropping a folder in each place and
registering it in the module list; the core compiler never changes. If your
feature is optional or platform-specific, it belongs in an extension rather than
in `src/codegen`. Bundled extensions are listed in
[../../src/extensions/catalog.ts](../../src/extensions/catalog.ts) — an extension
listed there but not enabled produces the actionable `pass --ext <name>` hint, so
add modules to the list even when the feature is off by default.

Extension authoring from C++/Rust without touching the compiler is documented in
[../../examples/extensions/README.md](../../examples/extensions/README.md).

## Adding a diagnostic

1. Add a stable code to the enum grouped by pipeline stage in
   [../../src/diagnostics/diagnostic.ts](../../src/diagnostics/diagnostic.ts)
   (1xxx lexer, 2xxx parser, 3xxx binder, 4xxx checker, 5xxx codegen, 6xxx
   driver). Codes are a public interface — never renumber one.
2. Emit it with the most specific range you have; `formatDiagnostic` renders the
   file, line, column, excerpt and caret from it.
3. Make the message actionable, in the style of the existing ones: say what is
   wrong *and* what to do (`pass --ext node`, `use an ESM import`, …). If a
   reader needs more, the CLI hint layer maps codes to a document — extend that
   map in [../../src/cli/main.ts](../../src/cli/main.ts) when you add a code.
4. Cover it in `tests/diagnostics` or the module's own test.

## Documentation is part of the change

A feature is not done until the docs match:

| Document | Update when |
| --- | --- |
| [../implemented/](../implemented/) — the page that owns the feature | a feature starts working |
| [../unimplemented/](../unimplemented/) — the page that owns the limitation | a limitation appears or is lifted |
| [../implemented.md](../implemented.md) / [../unimplemented.md](../unimplemented.md) | a whole new page is added (link it from the index) |
| [../implemented/node.md](../implemented/node.md) / [../unimplemented/node.md](../unimplemented/node.md) | Node module coverage changes |
| [language-support.md](./language-support.md) | the AI-facing summary of the above changes |
| [../requirements.md](../requirements.md) | the toolchain or platform requirements change |
| [cli.md](./cli.md) | a flag, config field or environment variable changes |

Each feature area owns one small page, so a feature branch edits the page for
its area (and the page's Chinese translation) instead of a monolith. The index
page's "Where does a change belong?" table maps a change to its page. A test
(`tests/docs/structure.test.ts`) checks that every English page has a Chinese
counterpart and is linked from its index.

Keep the Chinese translation (`doc/zh-CN/`, `doc/ai/zh-CN/`) in step with the
English source; a half-translated page is worse than none because it silently
goes stale.

## Repository hygiene

- **600 lines per code file**, enforced by ESLint (`max-lines`) for TS/JS and by
  [scripts/check-file-length.ts](../../scripts/check-file-length.ts) for C, C++,
  Rust, `.inc` and shell files. Split by responsibility instead of growing a
  file; vendored sources are exempt.
- **No `any`**; `prefer-const` and `eqeqeq` are errors. The
  declaration-merging pattern in the parser/generator is deliberately allowed.
- **Public API changes** go through [../../src/index.ts](../../src/index.ts) and
  must keep the `xbintsc` / `xbintsc/driver` export maps in
  [../../package.json](../../package.json) valid.
- `npm run package-release` assembles the per-platform archives into
  `dist/release/`; the release workflow owns tagging, so never push a tag by
  hand.
