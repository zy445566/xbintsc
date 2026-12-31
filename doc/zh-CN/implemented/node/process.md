# `process` 对象

> 属于[Node 扩展：已实现](../node.md) · [English](../../../implemented/node/process.md)

实现位置：`src/extensions/node/process/index.ts`、`runtime/ext_node/process/process.c`、
`runtime/ext_node/process/streams.c`

方法调用降为 `xt_process_call(<name>, argc, argv)`，属性读取降为
`xt_process_get(<name>)`，属性写入降为 `xt_process_set(<name>, value)`（见
`src/codegen/generator/tables.ts` 中的 `NAMESPACE_STATICS` /
`NAMESPACE_PROPERTIES` / `NAMESPACE_PROPERTY_SETTERS`）。通过
`import process from "process"` 导入后使用。

`process` 同时是一个一等对象值：`const { env } = process`、
`const p = process; p.stdout`、或把 `process` 传给辅助函数都可用。全局
`process` 与 `node:process` 的默认导出是同一个带钩子的对象：属性读取回退到
`xt_process_get`，方法被缓存为调用 `xt_process_call` 的闭包，对 `exitCode` /
`title` 的写入走 `xt_process_set`。chalk 的 supports-color 正是靠它解构
`{ env }`。

| 方法 / 属性 | 说明 |
| --- | --- |
| `process.cwd()` | 当前工作目录 |
| `process.exit([code])` | 先执行 "exit" 监听器，再以 `code` 退出 |
| `process.uptime()` | 进程运行时间（秒） |
| `process.hrtime()` | `[秒, 纳秒]` 数组 |
| `process.getuid()` | 用户 ID（Windows 返回 0） |
| `process.kill(pid[, signal])` | 发送信号（默认 `SIGTERM`）；负 pid 作用于进程组，信号 `0` 只检查进程是否存在，见下文 |
| `process.on` / `once` / `addListener` / `prependListener` | 注册事件监听器 |
| `process.off` / `removeListener` / `removeAllListeners` | 移除监听器 |
| `process.emit(event, ...args)` | 手动触发事件 |
| `process.nextTick(fn, ...args)` | 放入微任务队列 |
| `process.exitCode` | 可读可写，作为进程退出码 |
| `process.versions` | `{ node: "0.0.0" }`，没有 `bun` 键（`process.versions.bun` 为 `undefined`） |
| `process.platform` / `process.arch` | 平台 / 架构 |
| `process.pid` / `process.ppid` | 进程 ID / 父进程 ID |
| `process.argv` | 参数数组（`argv[0]` 为可执行文件） |
| `process.env` | 环境变量对象 |
| `process.execPath` | 当前可执行文件路径 |
| `process.version` / `process.title` | 占位版本字符串 / 可写标题 |
| `process.stdin` / `process.stdout` / `process.stderr` | 标准流，见下文 |

> `argv` 由生成的 `main` 通过 `xt_set_program_args` 捕获后提供给运行时。

## `process.kill` 与信号

`os.constants.signals` 列出的所有信号名（`SIGKILL`、`SIGTERM`、`SIGINT` 等，也接受
不带 `SIG` 前缀的写法）在所有平台上都能识别，数字信号原样传入。信号 `0` 只探测进程
是否存在，未知信号名抛出 `Error: Unknown signal`。

在 POSIX 上，信号编号交给 `kill(2)`，因此负 pid 作用于整个进程组——这是停掉
`detached` 子进程及其全部子进程的方式。Windows 既没有信号也没有进程组：任何非零信号
都通过 `TerminateProcess` 终止那一个进程，负 pid 返回 `ESRCH` 而不是指向某个进程组。
两个平台都与 Node 一致：进程已消失返回 `ESRCH`，无权操作返回 `EPERM`。

[`ChildProcess.kill([signal])`](./child-process.md) 走同一套辅助函数：信号名、错误码
相同，子进程已消失时返回 `false` 而不是抛错。

## 退出与退出码

生成的 `main` 以 `xt_finish()` 结尾：它只执行一次 "exit" 监听器，并返回程序
要求的退出码，因此 `process.exitCode = 1` 与 `process.exit(1)` 都会传给父进程。
`process.exit(code)` 会先执行监听器，所以监听器拿到的参数就是最终退出码。

## 标准流

`process.stdout` / `process.stderr` 是缓存的事件发射器对象，带 `write(text)`、
`end()`、`destroy()`、`fd`、`isTTY`、`columns`、`rows`。`columns`/`rows` 取自
控制台窗口（Windows）或 `TIOCGWINSZ`（POSIX），否则回退到 `COLUMNS`/`LINES`
和 80x24；它们是创建对象时的快照。

Windows 上写入控制台句柄时，`write()` 会把 UTF-8 文本转成 UTF-16 并调用
`WriteConsoleW`（与 Node/libuv 一致），因此控制台输出代码页不会再解码这些
字节：框线、中文等无需 `chcp` 即可正确显示。管道和文件仍写 UTF-8 字节。
控制台输出还会开启 `ENABLE_VIRTUAL_TERMINAL_PROCESSING`，ANSI 转义会被
正常解释。

`process.stdin` 同样是缓存的事件发射器：

| 成员 | 说明 |
| --- | --- |
| `on("data", fn)` / `once` / `off` | 添加 "data" 监听器会切换到流动模式 |
| `resume()` / `pause()` | 开始 / 停止读取 |
| `setEncoding(name)` | 记录 `encoding`；数据块始终是 UTF-8 字符串 |
| `setRawMode(bool)` | 控制台/终端 raw 模式，见下文 |
| `destroy()` | 停止读取 |
| `isTTY` / `isRaw` / `fd` / `readable` | 流状态 |

阻塞读取运行在异步 I/O 线程池上（Windows 的 `WSAPoll` 只能监听 socket，无法监听控制台或管道），
完成后回到主线程把字节解码成字符串，以不超过 4096 字节的块通过 `data` 事件发出。
输入结束先发 `end`，再发 `close`。

在 Windows 上，stdin 是控制台时，程序运行期间会把控制台输入代码页切换为 UTF-8，
退出时恢复原来的代码页；因此输入的中文会以 UTF-8 字节到达并正确解码。管道输入不受
影响。

raw 模式在 Windows 上打开 `ENABLE_VIRTUAL_TERMINAL_INPUT`，在 POSIX 上使用
`termios` raw 模式，这样 TUI 每次按键就能收到转义序列，而不是按行缓冲的文本。
`atexit` 处理器会恢复原来的模式，因此程序即使没有调用 `setRawMode(false)` 退出，
终端仍然可用。

已知限制：

- 没有 `resize` 事件：`stdout.on("resize", fn)` 能注册但永远不会触发。
- 没有信号事件：`process.on("SIGINT", fn)` 永远不会触发。raw 模式下 Ctrl+C 作为
  输入（`"\u0003"`）送达，这正是 TUI 需要的；行缓冲模式下的程序走系统默认行为。
- 数据块是字符串而不是 `Buffer`，也没有 `read(size)` 拉取接口。
- `process.on` 的监听器挂在发射器对象上；`prependListener` 与 `on` 一样追加，
  触发顺序即注册顺序。
