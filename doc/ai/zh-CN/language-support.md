# 语言支持范围：什么能编译，什么行为不同

xbintsc 编译 TypeScript 的一个**实用子集**。本页用来判断你能写什么；要精确措辞请
点开链接。

权威细节（始终最新、篇幅长得多）：

- [../../zh-CN/implemented.md](../../zh-CN/implemented.md) —— 所有已实现能力，按编译器阶段组织
- [../../zh-CN/unimplemented.md](../../zh-CN/unimplemented.md) —— 不支持的语法、行为偏差，按领域分页
- [../../zh-CN/implemented/node.md](../../zh-CN/implemented/node.md) / [../../zh-CN/unimplemented/node.md](../../zh-CN/unimplemented/node.md) —— Node 扩展

## 图例

| 标记 | 含义 |
| --- | --- |
| ✅ | 与 Node/TypeScript 一致 |
| ⚠️ | 可用，但与标准行为有偏差 |
| 🚫 | 被拒绝——语法错误或 `UnsupportedFeature` |
| — | 被解析后擦除，运行时无任何作用 |

## 语句与声明

| 特性 | 状态 | 说明 |
| --- | --- | --- |
| `var`/`let`/`const`、块、`if`、`for`、`for...of`、`for...in`、`while`、`do...while` | ✅ | `for...in` 只枚举自有键（不含原型链） |
| `switch`、`break`、`continue`、标签 | ✅ | 含带标签的 `break`/`continue` |
| `try`/`catch`/`finally`、`throw` | ✅ | 提前 `return`/`break`/`continue` 时 `finally` 仍会执行 |
| `function`、箭头函数、默认参数/剩余参数 | ✅ | |
| `namespace`/`module` 声明 | 🚫 | 解析 ✓，代码生成 ✗ |
| `with`、`debugger` | 🚫 | 不支持 |
| 顶层 `await` | ⚠️ | 会在事件循环上阻塞直到 Promise settle（不会像 ES module 那样让出模块主体）；建议包进 `async` 函数 |

## 表达式与运算符

| 特性 | 状态 | 说明 |
| --- | --- | --- |
| 算术、位运算、逻辑、比较、赋值运算符 | ✅ | `+` 与 `ToPrimitive` 强转与 Node 一致 |
| `===`/`!==`/`==`/`!=` | ✅ | 宽松相等与 Node 一致 |
| 可选链 `?.`、空值合并 `??`、逻辑赋值 `??=` | ✅ | 整条链的短路都已实现 |
| 模板字符串、标签模板 | ✅ | 标签模板提供 `raw` 与 `String.raw` |
| 调用/数组/对象字面量中的展开与剩余 | ✅ | |
| 解构（绑定、参数、嵌套） | ✅ | 支持默认值与剩余 |
| `delete`、`in`、`instanceof`、`typeof` | ✅ | |
| 逗号运算符、`void` | ✅ | |
| `new.target` | 🚫 | 能解析，但会给出明确的 `UnsupportedFeature` |
| `import.meta` | ✅ | `url`、`dirname`、`filename`（由可执行文件路径解析）；`build` = `{ compiler: "xbintsc", version, target }` |
| `super` | ✅ | `super()` 与 `super.x` 由当前定义的类解析，任意继承深度都正确 |

## 函数、类与对象

| 特性 | 状态 | 说明 |
| --- | --- | --- |
| 闭包（通过 box 按引用捕获） | ✅ | 直接调用与闭包调用共用一条 ABI；函数**声明**同样会捕获，因此具名函数能读写外层状态 |
| `this`、方法调用、箭头函数词法 `this` | ✅ | 与 JS 不同：箭头函数有自己的 `arguments` |
| `call`/`apply`/`bind`、`fn.name`/`fn.length` | ✅ | bind 出的闭包不跟踪部分应用后的 `length` |
| 一等内置方法（把 `arr.map` 当值用） | ✅ | 暴露为*未绑定*方法值；脱离接收者调用时与 JS 一样抛错 |
| `fn.toString()` | ⚠️ | 返回 `function name() { [native code] }`，不是源码 |
| 类：字段、方法、静态成员、`static { ... }` 静态块、getter/setter、`extends`/`super`、`instanceof` | ✅ | 静态块编译为一个静态方法，在类定义时调用 |
| 构造器参数属性 `constructor(public x: T)` | ✅ | |
| `#private` 字段/方法/静态成员 | ⚠️ | 以字面量 `#x` 键存储；不做访问控制；父子类同名可能互相覆盖 |
| `enum`/`const enum` | ✅ | 正向 + 反向映射 |
| `private`/`protected`/`public`/`readonly`/`abstract`/`implements`/`override` | — | 被擦除，无访问控制 |
| 生成器 `function*`、`yield`、`yield*` | ✅ | 同步与 `async function*`；支持 `for await...of` 与 `Symbol.asyncIterator` |；不带操作数的 `yield`（如 `yield, next())`）产出 `undefined` |
| `arguments` 对象 | ✅ | 隐式提供；箭头函数看到的是自己的参数 |
| 参数个数校验 | ⚠️ | 对本地可见函数 / `const` 箭头函数的直接调用会检查（`TS4004`）；方法、导入、展开实参与重新赋值后的绑定不检查。`--no-check` 可关闭 |

## 异步、Promise 与事件循环

| 特性 | 状态 | 说明 |
| --- | --- | --- |
| `async`/`await`、`Promise`、`Promise.all` | ✅ | 真实挂起：async 函数体运行在栈式协程上，等待**未 settle** 的 Promise 时暂停，settle 后恢复。每次 `await` 都会让出一次，已 settle 的值或非 Promise 也会像 Node 一样排入微任务 |
| 未处理的 rejection | ✅ | 与 Node 默认行为一致：事件循环排空后在 stderr 打印 `Unhandled promise rejection` 并以状态码 1 退出。`.catch`、`await` 外层 `try`、或稍后在定时器里补挂的处理函数都算已处理 |
| `setTimeout` 与回调 | ✅ | 定时器运行在核心事件循环上；`await new Promise(r => setTimeout(r, ms))` 可用 |
| `queueMicrotask` / `setImmediate` / `performance.now` | ✅ | 微任务与 Promise 共用 FIFO 队列；`setImmediate` 是零延迟定时器，返回数字 id；`performance.now` 返回单调递增的毫秒小数 |
| 套接字/服务端（`http`、`net`、`dgram`） | ✅ | 回调在事件循环上执行，可以 settle 你正在 await 的 Promise（测试含 `net`/`http` 示例） |
| `fs/promises` | ✅ | 文件、目录与 `FileHandle` 操作跑在异步 I/O 线程池上，并在 reactor 上 settle，等待期间定时器与套接字继续运行 |
| 全局 `fetch` | ✅ | HTTP/1.1 客户端，connect/send/receive 跑在同一线程池；`await fetch(...)` 会让出，重定向在 reactor 上处理。支持 `http://` 与 `https://`（可选 `tls` 链接特性，mbedTLS；由 `https://` 字面量或 `--feature tls` 选中），resolve 前缓冲整个响应体 |
| Web Streams | ✅ | `ReadableStream` / `WritableStream` / `TransformStream`、默认读写器、控制器、队列策略、`tee`、`pipeTo`/`pipeThrough`、异步迭代、`ReadableStream.from` 以及文本编解码流。`start`/`pull`/`write`/`flush` 可返回 Promise。不支持 BYOB 字节流与压缩流；`node:stream/web` 重新导出同一批类 |
| worker 线程 / Web Worker | ⚠️ | 进程隔离的 worker：`node:worker_threads` 与 `webworker` 扩展共用回环控制 socket，双向 `postMessage` 加结构化克隆、`MessageChannel`、`terminate()`。没有真正的线程，不支持端口转移；worker 脚本就是当前二进制（`import.meta.filename` 加 `isMainThread`） |
| `async` 生成器 | ✅ | 可在 `await` 与 `yield` 处挂起；每次 `.next()` 返回 Promise；支持 `for await...of` |

## 类型：结构化检查后擦除

默认开启的[语义检查](../implemented/checker.md)会解析一个小型结构化 TypeScript
类型子集并检查；代码生成阶段仍然擦除所有类型语法。检查器覆盖：

| 构造 | 状态 |
| --- | --- |
| 类型注解、接口、类型别名、对象/数组/函数类型 | ✅ 解析并结构化检查，然后擦除 |
| 初始化、赋值、返回值与实参的可赋值性 | ✅ 只报确定不匹配（`TS4001`）；没有完整推断 |
| `const` 字面量 / 类实例 / 接口上的属性是否存在 | ✅ 默认检查；动态形状会放过（`TS4003`） |
| 调用确定不可调用的值 | ✅（`TS4002`） |
| 未定义名（`TS3002`）、同作用域重复声明（`TS3001`）、实参个数（`TS4004`） | ✅ 默认检查；`--no-check` 可全部关闭 |
| 简单泛型（`T`、`T[]`、显式类型实参） | ✅ 在调用处推断 |
| 流收窄（`typeof`、`!== null`、`instanceof`、真值判断） | ✅ 在 `if`/`else` 与条件表达式内 |
| `const` 类型参数、映射类型 `readonly`/`+`/`-` 修饰符、`as` 键重映射、具名元组成员 | ✅ 解析后擦除（仅类型） |
| 泛型约束、映射/条件类型、重载、完整推断 | 🚫 解析为 `any` |
| strict-null 与多余属性检查 | 🚫 |
| `as`、`satisfies`、非空断言 `!` | — 被擦除的断言，不做校验 |

`const x: number = "hello"` 现在会报编译错误（`TS4001`）。检查器刻意保守：
模型叫不出名字的东西都是 `any`，因此不支持的语法最多隐藏一个 bug，
绝不会拒绝能正常工作的代码。

## 标准库

已实现：`Math`、`JSON`、`Date`、`RegExp`、`Map`、`Set`、`WeakMap`/`WeakSet`/`WeakRef`/`FinalizationRegistry`、
`Symbol`、`Error` 家族、`BigInt`、`Array`/`String`/`Number`/`Object` 方法、TypedArray、
带捕获组的 `String.prototype.match`/`matchAll`/`split`/`replace`、
`String.prototype.normalize`（`NFC`/`NFD`/`NFKC`/`NFKD`，可选 `unicode`
特性）与 `*`/`+`/`?`/`{n,m}`
正则量词、不可变数组方法
（`toReversed`、`toSorted`、`toSpliced`、`with`）、全局 URI 函数、
一等公民内建构造器（`const A = Array; new A(...)`、`A.isArray`、`x instanceof A`）
与 `Object.prototype`（`Object.getPrototypeOf({}) === Object.prototype`）。
`Math` 既是命名空间也是一等对象（`const cos = Math.cos`、`const { sqrt, PI } = Math`），
`Object.defineProperties` 可一次安装多个属性描述符。

| 缺失或行为不同 | 状态 |
| --- | --- |
| `structuredClone` | ✅ 数组、对象、Map、Set、Date、RegExp 与类型化数组 |
| `Error.stack` 采集 | ⚠️ 函数级帧（名称/文件/行号），没有列号；生成器函数体不产生帧 |
| 全局 RegExp `lastIndex` | ⚠️ `/g`、`/y` 下 `test`/`exec` 忽略它 |
| `FinalizationRegistry` 回调 | ⚠️ 提供 `register`/`unregister`/`cleanupSome`，但回调从不执行（stop-the-world 收集器无法重入分配） |
| 稀疏数组空洞、数组越界 | ⚠️ 不区分空洞；越界读得 `undefined` |

完整列表见[未实现：标准库](../../unimplemented/stdlib.md)。

## WebAssembly

`WebAssembly.validate`、`compile`、`instantiate`、`Module`、`Instance`、导出的
函数/内存以及 JS 函数导入都由 vendored **wasm3** 解释器支撑（可选的 `wasm`
链接特性，程序提到 `WebAssembly` 时自动选择；`--feature wasm` 可强制启用）。
`i64` 值使用 BigInt，`import bytes from "./x.wasm"`（或 `with { type: "wasm" }`）
会把模块作为 `Uint8Array` 嵌入。导出的 table/global 和非函数导入尚未包装；见
[已实现：WebAssembly](../../implemented/wasm.md) 与
[未实现：WebAssembly](../../unimplemented/wasm.md)。

## 模块

| 特性 | 状态 | 说明 |
| --- | --- | --- |
| ESM `import`/`export` | ✅ | |
| 相对路径多文件打包 | ✅ | `./helper.js` 会解析到 `helper.ts` |
| Import attributes（`with` / `assert`） | ✅ | `type: "json" \| "text" \| "css" \| "bytes" \| "wasm"`，可用于 import、再导出与 `import()`；类型决定加载器与无后缀说明符探测的后缀（`./config` + `type: "json"` 加载 `config.json`）。未知类型报错 |
| `import * as ns`、默认导入与具名导入 | ✅ | |
| Node 内置模块 | ✅ | 仅在 `--ext node` 下——见 [extensions.md](./extensions.md) |
| 裸第三方 npm 包 | ⚠️ | 从 `node_modules` 解析并作为源码打包（ESM 和 CommonJS 均支持）；运行时不做包查找，循环依赖会被拒绝 |
| `require()` / CommonJS | ⚠️ | 在自己的源码里会被拒绝并提示改用 `import`；`node_modules` 内的 CommonJS 包由打包器处理 |
| 循环依赖 | 🚫 | 仅限值导入；`import type` / `export type` 会被擦除，不构成依赖边 |
| 实时绑定 | ⚠️ | 导入与命名空间成员都是快照 |
| `__dirname`、`__filename` | 🚫 | 请使用 `import.meta.dirname` / `import.meta.filename` |

## 字符串、数字与内存

| 项目 | 行为 |
| --- | --- |
| `String.prototype.length` | ✅ UTF-16 码元（`"中文😀".length === 4`）；索引、`slice`、`indexOf`、`split`、`padStart`、`codePointAt` 使用同一模型。底层仍以 UTF-8 存储 |
| 正则 Unicode 匹配 | ⚠️ 引擎按字节工作：字面量 `中` 仍能匹配，但 `.` 与字符类每次只消费一个字节，`\d`/`\w` 仍是 ASCII。匹配偏移（`match.index`、`search`、替换回调）按 UTF-16 码元报告 |
| 数字格式化与强转 | ✅ 与 Node 一致（`toFixed`、`toPrecision`、十六/八/二进制解析） |
| `BigInt` | ✅ 已实现 |
| 垃圾回收 | ✅ 非移动标记清扫；显式根 + C 栈保守扫描；单线程、stop-the-world。`WeakMap`/`WeakSet` 键使用 ephemeron 不动点，`WeakRef` 目标不可达时清空；保守栈上的残留字可能延迟清空 |
| 线程 | 🚫 没有操作系统线程；worker（`node:worker_threads` 与 `webworker` 扩展）是独立进程，消息靠复制 |

## 平台

构建目标覆盖 macOS、Linux、Windows 的 x64 与 arm64。Windows 上是 **MSVC ABI**，
编译器必须是面向 MSVC 的 clang（Visual Studio 自带的 LLVM 即可）——见
[../../zh-CN/requirements.md](../../zh-CN/requirements.md)。需要 clang **16 或更新**。

## 写大程序之前

1. 扫一眼你要用的特性所在的行；凡标 ⚠️ 或 🚫 的，打开
   [../../zh-CN/unimplemented.md](../../zh-CN/unimplemented.md) 确认。
2. 用 `xbintsc emit app.ts` 做原型验证——这是确认某构造是否被支持最便宜的方式，
   不需要 clang。
3. 用 `xbintsc run app.ts` 跑真实程序；构建失败就去
   [troubleshooting.md](./troubleshooting.md)。
4. 需要精确对齐 Node 行为时，把同一程序在 Node 下跑一遍对比输出；项目自带测试套件
   就是这么做的差分验证。

