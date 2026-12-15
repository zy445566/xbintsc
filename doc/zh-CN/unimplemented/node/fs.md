# `fs` 模块

> 属于[Node 扩展：未实现](../node.md) · [English](../../../unimplemented/node/fs.md)

`fs` 实现了**同步** API 表面（文件、目录、描述符、元数据、链接、`cp`、`glob`、`Dir`、`constants`），`fs/promises` 则把每个文件/描述符操作跑在异步 I/O 线程池上（见[已实现：`fs`](../../implemented/node/fs.md)与[已实现：`fs/promises`](../../implemented/node/fs-promises.md)）。仍缺少的主要是需要不同后端或回调管线的 API：

| 未实现 API | 类别 |
| --- | --- |
| `watchFile` / `unwatchFile` | 仍是永不触发的 API 形态对象；`watch` / `fs.promises.watch` 已使用真实后端 |
| `openAsBlob`、`statfs` 回调形式、`rmdir` 的 `maxRetries` / `retryDelay` | 需异步重试的杂项选项 |
| `glob` 的 `exclude` / `follow`、`cp` 的 `filter` | 选项回调 |

`watch` 是真实的，但基于**轮询**（100 ms 快照线程），不是 inotify / kqueue /
`ReadDirectoryChangesW`；其延迟与选项限制见
[`fs/promises` 缺口页](./fs-promises.md)。

## 读取语义缺口

- `readFileSync` 支持编码选项（默认/`utf8`/`ascii`/`latin1`/`binary`/`hex`/`base64`/`base64url`），但默认**不返回 `Buffer`**：即使提供了 `Buffer`（以普通对象模拟），`readFileSync` 仍以字符串返回。要读取原始字节请显式指定。
- 未实现 `utf16le` / `ucs2` 解码（按文本返回字节）。
- `watchFile` / `unwatchFile` 返回 API 形态的发射器对象，`.close()` / `.on()` 方法存在但**不会触发**事件（`Dir.read(cb)` / `close(cb)` 与 `watch` 本身已与 Node 一致）。
- `createReadStream` / `createWriteStream` 是同步的、按分块处理的流：没有背压，没有异步 flush，`createReadStream({ signal })` 会被忽略。它们可用于 `for await`、`yield*`、`.on("data")`、`.pipe` 与 `pipeline`，但分块之间会阻塞线程。（`fs/promises` 的 `FileHandle.createReadStream` / `createWriteStream` / `readableWebStream` 是异步的。）
- `mkdtempSync` 总是向前缀追加 6 个随机字符（不要求以 `XXXXXX` 结尾）。
- `globSync` 支持 `*`、`?`、`[...]`、`**`，但不支持 `exclude` 回调与 `follow`；`**` 不跟随符号链接（与 Node 默认一致）。
- `cpSync` 的符号链接处理在常见场景下与 Node 一致，但不支持 `verbatimSymlinks`。
- 平台差异：Windows 上 `readlinkSync` 抛 `ENOSYS`，`chmodSync` / `lchmodSync` / `chownSync` / `lchownSync` / `fchmodSync` / `fchownSync` 为空操作；`statfsSync` 在 Windows/AIX/Sun 返回全零字段；`lutimesSync` 在 macOS/Windows 退化为 `utimesSync`。
