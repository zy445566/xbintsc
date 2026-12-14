# `zlib` 模块

> 属于[Node 扩展：已实现](../node.md) · [English](../../../implemented/node/zlib.md)

实现位置：`src/extensions/node/zlib/index.ts`、`runtime/ext_node/zlib/codec.c`、
`runtime/ext_node/zlib/zlib.c`

gzip（RFC 1952）、zlib（RFC 1950）与 raw DEFLATE（RFC 1951）的压缩与解压均已实现。

## 同步 API

| 函数 | 说明 |
| --- | --- |
| `deflateSync(buf)` / `inflateSync(buf)` | zlib 封装，校验 Adler-32 |
| `deflateRawSync(buf)` / `inflateRawSync(buf)` | raw DEFLATE |
| `gzipSync(buf)` / `gunzipSync(buf)` | gzip 封装，校验 CRC-32 与 ISIZE；会解析 `FEXTRA` / `FNAME` / `FCOMMENT` / `FHCRC` 头 |
| `unzipSync(buf)` | 有 gzip 魔数时按 gzip 解，否则按 zlib 解 |
| `crc32(data[, value])` | IEEE CRC-32；`value` 可续接上一次校验值 |
| `constants` / `Z_DEFAULT_WINDOWBITS` | `Z_*` 刷新、错误与策略常量 |

输入可以是字符串、`Buffer` 或 TypedArray，结果始终是 `Buffer`。数据损坏时抛出
`Error`，其 `.code` 为 zlib 错误码（如 `Z_DATA_ERROR`）。`options` 参数
（`level`、`dictionary` 等）会被忽略。

## 转换描述符

`createGzip`、`createGunzip`、`createDeflate`、`createInflate`、
`createDeflateRaw`、`createInflateRaw` 与 `createUnzip` 返回描述符，供
[`stream/promises`](./stream-promises.md) 的 `pipeline` 作用于整个负载。它们不是
`Transform` 实例：没有 `write` / `on` / `pipe`，只能作为 pipeline 的一个阶段使用。

## 压缩后端

压缩与解压使用可选的 **`compression` 链接特性**（miniz）。程序中出现 zlib 相关
名字时会自动选中该特性，其源码来自 `vendor/miniz`（`npm run vendor`）。

没有 miniz 时，编码器回退为 DEFLATE stored 块（合法但不会变小），解码器也只能
读取 stored 块；遇到真正的压缩数据会抛出错误并提示缺少链接特性。

## 限制

- 只解单成员 gzip；拼接的多个 gzip 成员会被当作损坏数据拒绝。
- 带预置字典的 zlib 流会被拒绝。
- 未链接 brotli 与 zstd：`createBrotliCompress` / `createBrotliDecompress` /
  `createZstdCompress` / `createZstdDecompress` 是描述符，pipeline 应用时报明确
  错误；`zstdCompressSync` / `zstdDecompressSync` 也抛出同样的错误。
- 转换是整块处理：pipeline 阶段一次性处理完整负载，而不是分块流式编解码。
