# `child_process`

> Part of [Node extension: implemented](../node.md) · [简体中文](../../zh-CN/implemented/node/child-process.md)

Location: `src/extensions/node/child_process/index.ts`, `runtime/ext_node/child_process/`

`spawnSync(command, args[, options])` runs a program to completion and returns
`{ status, stdout, stderr }`. `options.cwd` sets the working directory,
`options.env` replaces the child's environment, and `options.stdio: "inherit"`
hands the child the parent's stdout/stderr (used by `xbintsc run`, so a
compiled program's output streams live); otherwise stdout/stderr are captured
as UTF-8 strings.

| Option | Notes |
| --- | --- |
| `cwd` | working directory for the child |
| `env` | the child's complete environment; omit it to inherit, spread `process.env` into it to extend |
| `stdio: "inherit"` | share the parent's stdout/stderr instead of capturing |
| `detached` | start the child in its own process group/session, so a negative pid can kill the whole tree (POSIX; on Windows it only detaches the console — see [`process.kill`](./process.md#processkill-and-signals)) |
| `encoding` | accepted and ignored (output is always decoded as UTF-8) |

`env` follows Node's replace semantics: a present object *is* the environment,
so a variable the caller does not list is absent in the child. That is what lets
a caller hand a toolchain a specific `SDKROOT`, `INCLUDE` or `LIB` without
leaking its own shell setup — and what the macOS SDK fix relies on, because a
self-hosted compiler runs this same code.

The asynchronous forms are implemented too:

- `spawn(command, args[, options])` returns a `ChildProcess` whose `pid` is the
  real child id, whose `stdout`/`stderr` are `Readable` streams delivering
  `Buffer` chunks, whose `stdin` is a `Writable` stream wired to the child's
  standard input (unless `stdio[0]` says otherwise), and which emits
  `exit`/`close`/`error`;
- `execFile(file, args[, options], callback)` runs without a shell and calls
  `callback(error, stdout)`;
- `execSync(command[, options])` runs through the platform shell (`cmd /c` on
  Windows, `/bin/sh -c` elsewhere) and returns the captured stdout string.

`child.kill([signal])` sends a signal (default `SIGTERM`) through the same
helpers as [`process.kill`](./process.md#processkill-and-signals), so it accepts
the same signal names and reports the same `ESRCH`/`EPERM`/`EINVAL` codes. It
answers `true` when the signal was delivered and `false` once the process is
gone — Node's reply for a destroyed handle — so a caller can end a child
without a `try` block. `child.killed` and `signalCode` are not tracked.

They accept the same `cwd`/`env` options as `spawnSync`; `stdio` additionally
accepts `"ignore"` (discard the child's stdout/stderr) and `detached` starts a
new session (`setsid` on POSIX; `DETACHED_PROCESS` on Windows, where there are no
process groups). The `spawn`/`execFile` `stdio` option also takes Node's array
form `[stdin, stdout, stderr]`: entry 0 may be `"pipe"` (the default),
`"ignore"` (the child reads NUL/`/dev/null`) or `"inherit"`; entries 1 and 2
accept `"pipe"` and `"ignore"`, and any other mode is treated as `"pipe"`. A
piped stdin is the common way to hand a command to a shell (`bash -s`,
`sh -s`), and `stdin.end(text)` writes the text and closes the pipe so the
child sees EOF. The process is launched before `spawn` returns, so `child.pid`
is available synchronously; capturing its output still runs on the async I/O
pool, so a pending `spawn`/`execFile` does not stall the reactor. Output chunks
are delivered when the capture completes (just before `exit`/`close`)
rather than progressively while the child runs.

The synchronous path lives in `child_process.c`; the asynchronous worker is
platform-split (`spawn_win.c` / `spawn_posix.c`, selected by the extension's
`runtimeSources()`). On Windows the child is launched with `CreateProcess` and
its stdout/stderr are drained through anonymous pipes by reader threads; on
POSIX it is forked and `execvp`ed with pipes drained by `poll(2)`. No temporary
files are used, so a locked-down `%TEMP%` cannot break `spawnSync`, and output
larger than a pipe buffer cannot deadlock.

```ts
import { spawnSync, spawn, execFile, execSync } from "child_process";

const result = spawnSync("clang", ["--version"], { encoding: "utf8" });
console.log(result.status, result.stdout.split("\n")[0]);

const child = spawn("clang", ["--version"]);
child.stdout.on("data", (chunk: Buffer) => console.log(chunk.toString()));

execFile("clang", ["--version"], (error: unknown, stdout: string) => console.log(stdout));

console.log(execSync("clang --version"));
```
