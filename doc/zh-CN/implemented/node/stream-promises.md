# `stream/promises` 模块

> 属于[Node 扩展：已实现](../node.md) · [English](../../../implemented/node/stream-promises.md)

实现位置：`src/extensions/node/stream-promises/index.ts`、
`runtime/ext_node/stream/pipeline.c`

`pipeline(...)` 与 `finished(stream)` 基于同步流模型实现：工作在调用栈上完成，
promise 在返回时（或观察到的流触发完成事件时）落定。

## `pipeline(source, ...transforms, destination)`

- **源**：任意可读 node 流——`fs.createReadStream`、`Readable.from(...)`、带
  `read` 钩子的 `Readable`、`Duplex`、`Transform`、`PassThrough`——或带 `_path`
  属性的对象（fs 流描述符）。fs 读取流通过其 `data` 事件被驱动。
- **转换**：`zlib.createGzip()` 及 [zlib](./zlib.md) 的其他描述符、`PassThrough`
  （直通），或用户 `Transform` / `Duplex`。用户转换把整个负载作为单个分块接收，
  其产出的分块会被收集；回调必须同步调用。
- **目标**：任意可写 node 流（`fs.createWriteStream`、`Writable`、`Duplex`、
  `Transform`、`PassThrough`）或带 `_path` 的对象。
- 目标写完并 `end()` 后以 `undefined` resolve。
- 失败时 reject 一个 `Error`：不可读的源、不支持的参数（`TypeError`）、
  打开/写入失败（`code: "ENOENT"` / `"EIO"`）或压缩数据损坏
  （`code: "Z_DATA_ERROR"`）。失败不再被静默吞掉。

## `finished(stream)`

流触发 `end`、`finish` 或 `close` 时 resolve；触发 `error` 时以该错误 reject。
已经结束的流立即 resolve。fs 读取流会被读到 `end`。

## 限制

pipeline 是**同步且面向字节**的：

- 异步转换回调、定时器与 socket 生产者不会让 pipeline 等待；只有调用返回前发出
  的数据会被看到。
- `objectMode` 的分块会被转成字符串（`Buffer`/TypedArray 则按字节追加），
  分块边界不保留。
- 整个负载保存在内存中：没有背压，也没有部分 flush。
- zlib 转换一次性处理完整负载，而不是逐块流式处理。
