# `fs/promises` 模块

> 属于[Node 扩展：已实现](../node.md) · [English](../../../implemented/node/fs-promises.md)

实现位置：`src/extensions/node/fs-promises/index.ts`、`runtime/ext_node/fs/async_*.c`、
`runtime/ext_node/fs/async_streams.c`、`runtime/ext_node/fs/promises.c`、
`runtime/ext_node/fs/watch.c`、`runtime/ext_node/fs/watch_backend.c`

每个函数都会向运行时的异步 I/O 线程池（`runtime/xt_async_io.c`）提交一个 job：阻塞的系统调用在 worker 线程上执行，promise 在事件循环上 settle。因此 `await` 在大文件读取、慢速网络文件系统或描述符操作进行期间会让出，`then` / `catch` 保持标准 Promise 语义。失败时会以与同步形式相同的 Node `Error`（含 `code` / `errno` / `syscall` / `path`）**reject**。

`fs.promises` 也可从 `fs` 模块访问（`import { promises as fsp } from "fs"`），两个命名空间都暴露 `constants` 对象。

Promise 导出：`readFile`、`writeFile`、`appendFile`、`mkdir`、`readdir`、`rm`、`unlink`、`rmdir`、`rename`、`copyFile`、`cp`、`realpath`、`stat`、`lstat`、`statfs`、`access`、`open`、`chmod`、`lchmod`、`chown`、`lchown`、`truncate`、`utimes`、`lutimes`、`link`、`symlink`、`readlink`、`mkdtemp`、`opendir`、`glob`、`watch`。

`readFile`、`writeFile`、`appendFile`、`cp`、`rm`、`FileHandle` 的 `readFile` / `writeFile` / `appendFile` 形式以及 `watch` 接受 `{ signal }`。已 abort 的 signal 立即 reject；稍后 abort 会以 signal 的 `reason`（默认 `AbortError`）reject 挂起的 promise，并丢弃 worker 的结果。已经开始执行的系统调用无法被中断，因此磁盘上的操作仍可能完成。

## `FileHandle`

`open(...)` 解析为 **`FileHandle`**，带有：`read`、`write`、`readFile`、`writeFile`、`appendFile`、`close`、`stat`、`truncate`、`chmod`、`chown`、`utimes`、`sync`、`datasync`、`createReadStream`、`createWriteStream`、`readableWebStream`。这些方法都会 offload；`writeFile` / `appendFile` 支持 `{ flush: true }`（写后 fsync）与 `{ signal }`。

描述符语义与 Node（libuv 的 `pread`/`pwrite`）一致：

- `read(buffer, offset, length, position)` 填充调用方的 `Buffer`；数字 `position` **不会**移动描述符偏移，因此后续 `readFile()` 从调用方停留的位置继续。
- `readFile()` 从当前位置读到文件末尾。
- `appendFile()` 等同于在当前位置调用 `writeFile()`；要追加到文件末尾，请用 `"a"` 标志打开句柄。`open(path, "a")` 通过 `O_APPEND` 写入，因此每次写入都落在末尾。

## `Dir`

`opendir()` 解析为 `Dir`。`readSync` / `closeSync` 保持同步；`read([callback])` / `close([callback])` 在微任务上调用回调，省略回调时返回 Promise。`Dir` 也是异步可迭代对象（`for await (const entry of dir)`）。已关闭的 `Dir` 在继续读取或关闭时抛出 `ERR_DIR_CLOSED`。

## 流

`FileHandle.createReadStream`、`createWriteStream` 与 `readableWebStream` 产生真正的异步流：每次读取或写入一个分块都是 I/O 池上的一个 job，因此读取慢速文件系统不会阻塞定时器或其他 `await`。

- `createReadStream([options])` 支持 `start`（默认：句柄当前偏移）、`end`（含）、`highWaterMark`、`encoding`、`autoClose` 与 `signal`。它可异步迭代，支持 `on("data")` / `pipe`，`pause()` / `resume()` 会暂停与恢复读取泵。`autoClose` 在 EOF（或错误/abort）时关闭句柄，与 Node 一致。
- `createWriteStream([options])` 支持 `start`、`highWaterMark`、`autoClose`、`flush` 与 `signal`。排队字节达到 `highWaterMark` 后 `write()` 返回 `false`，队列清空时发出 `drain`；`write()` 回调与 `end()` 回调在对应分块落盘后触发。`bytesWritten` / `writableLength` 跟踪进度。
- `readableWebStream([options])` 通过读取流的异步迭代器，把同样的分块暴露为 WHATWG `ReadableStream`。

## `watch`

`watch(filename[, options])` 返回 `{ eventType, filename }` 记录的异步迭代器（Node 的 promise API），支持 `{ recursive, signal }`。`fs.watch` 返回发射器形态的 `FSWatcher`。两者都由 `runtime/ext_node/fs/watch_backend.c` 支撑：每个 watcher 一个线程，每 100 ms 对文件（或 `recursive` 时的目录树）做快照，并在 reactor 上报告 `rename`（创建/删除）与 `change`（mtime/size）事件。路径不存在时 `fs.watch` 抛出，`fs.promises.watch` 则在第一次 `next()` 时 reject。迭代器在有 `next()` 挂起时保持事件循环存活；`return()`（或 abort `{ signal }`）会关闭 watcher 并停止轮询线程。

## 工作线程池

工作由一个工作线程池执行（默认 4 个）。`UV_THREADPOOL_SIZE`（Node 的变量）或 xbintsc 独有的 `XT_ASYNC_WORKERS` 可在启动时覆盖它（1–1024），因此一次提交大量阻塞操作的程序可以扩大线程池，而不是排在 4 个 worker 之后。完成结果按每个 worker 的提交顺序派发；任何 job 都不会阻塞其他 `await`、定时器或套接字回调。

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

已知偏差见[未实现：`fs/promises`](../../unimplemented/node/fs-promises.md)。
