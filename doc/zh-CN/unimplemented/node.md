# Node 扩展：未实现

> 属于[未实现语法与功能](../unimplemented.md) · [English](../../unimplemented/node.md)

Node 扩展实现了 22 个模块以及事件循环集成；已实现表面按模块记录在
[Node 扩展：已实现](../implemented/node.md)。本节记录缺失或与 Node 不同之处。

## 目录

- [`fs`](./node/fs.md) —— `watchFile`、基于路径的异步流、选项回调
- [`fs/promises`](./node/fs-promises.md) —— 轮询 watcher 延迟、abort 无法中断系统调用、默认线程池大小
- [完全未实现的模块](./node/modules.md) —— `https`、`tls`、`cluster`、`vm` 等
- [`worker_threads`](./node/worker-threads.md) —— 无端口转移、无真正线程、无 `BroadcastChannel`
- [全局对象与命名空间](./node/globals.md) —— `global`、`__dirname`、`node_modules` 之外的 `require`
- [异步与事件循环模型](./node/async.md) —— 阻塞式 `net.connect`、无 keep-alive、默认大小的 offload 线程池
- [Bun 扩展](./node/bun.md) —— 仅为设计示例

模块的已实现页面会链接到对应限制页；限制解除后，把条目移到
`../implemented/node/` 下对应页面。
