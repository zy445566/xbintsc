# `fs/promises` 模块的缺口

> 属于[Node 扩展：未实现](../node.md) · [English](../../../unimplemented/node/fs-promises.md)

`fs/promises` 现在把阻塞 I/O offload 到异步 I/O 线程池，并在描述符偏移、`Dir`、文件监听、取消与 `FileHandle` 流上与 Node 一致（已实现表面见[已实现：`fs/promises`](../../implemented/node/fs-promises.md)）；剩余差异更窄：

- `watch` 是**轮询**后端：每个 watcher 每 100 ms 对路径做一次快照并比较修改时间与大小。它可移植并报告相同的 `rename` / `change` 事件，但最多有 100 ms 延迟、会合并同一次轮询内的事件、文件名始终为字符串（不支持 `{ encoding: "buffer" }`），也未实现 `persistent` / `unref`。
- `AbortSignal` 会立即 reject 挂起的 promise，但已经开始执行的阻塞系统调用无法中断：worker 会执行完并丢弃结果，因此操作仍可能已经生效。
- 线程池默认 4 个 worker（Node 的默认值）。`UV_THREADPOOL_SIZE` 或 `XT_ASYNC_WORKERS` 可在启动时扩大它，但超过池大小的操作仍会排队（它们永远不会阻塞事件循环）。
- `FileHandle.readableWebStream` 暴露读取流的 `Buffer` 分块（Node 给出 `Uint8Array`），且只支持默认流类型；未实现 `{ type: "bytes" }` 变体。
- `fs.watchFile` / `fs.unwatchFile` 仍是永不触发的 API 形态对象；只有 `fs.watch` 与 `fs.promises.watch` 使用真实后端。
- `fs.promises.watch` 迭代器只在有 `next()` promise 挂起时保持事件循环存活，因此空闲迭代器不会拖住进程（Node 的 watcher 在关闭前始终 persistent）。由于 xbintsc 的 `for await` 提前退出时不会调用迭代器的 `return()`，`break` 会让轮询线程一直运行到进程结束；要确定性停止，请调用 `return()` 或 abort signal。
