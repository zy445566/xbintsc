# 运行时偏差

> 属于[未实现语法与功能](../unimplemented.md) · [English](../../unimplemented/deviations.md)

这些特性**能编译、能运行**，但结果不完全符合 ECMAScript：

| 项 | 偏差 |
| --- | --- |
| 正则按字节匹配 | 引擎按 UTF-8 字节匹配：多字节字面量、`\uXXXX`/`\xHH` 原子与非 ASCII 字符类成员会消费完整码点，但 `.` 每次只消费一个字节，ASCII 字符类（`\d`/`\w`）仍是 ASCII。`exec` / `search` / 替换回调返回的偏移会转换为 UTF-16 码元 |
| 全局正则 `lastIndex` | `/g`、`/y` 正则的 `test` / `exec` 不推进也不读取调用方设置的 `lastIndex` |
| Unicode 属性转义 | `\p{...}` / `\P{...}` 被当作字面字符（`\p{P}` 匹配文本 `p{P}`），而不是 Unicode 字符类 |
| `URL` 解析器 | 只读 WHATWG 子集：未实现路径百分号编码、IDNA、setter 与 `searchParams` 实时联动；无协议引用按工作目录解析为 `file:` URL |
| 内置方法一等公民 | 以未绑定方法值实现（见[函数](./functions.md)）；`fn.toString()` 返回占位字符串而非源码文本 |
| `Date.prototype.toString()` | 返回 ISO 8601 形式（同 `toISOString()`），而不是 Node 的本地时间形式 `Thu Jan 01 1970 08:00:00 GMT+0800 (China Standard Time)`。`toDateString` / `toTimeString` / `toUTCString` / `toLocale*` 与 Node 兼容，因此可以组合出本地时间形式 |
| `Number.prototype.toString(radix)` 小数位 | 2 的幂次基数精确且与 Node 完全一致；其他基数会在能往返解析（半个 ULP）时停止，但采用*截断*而非四舍五入，因此 Node 输出最短舍入形式时可能多出几位（如 `(0.7071).toString(3)`） |
| `Function(...)` / `new Function(...)` | 会抛出异常，因为 xbintsc 没有动态代码求值。写成 `try { new Function("...")() } catch {}` 的特性检测会走非 eval 分支，与受 CSP 限制的环境一致；此前会静默返回空函数 |
| `for...in` | 枚举对象 / 数组 / 字符串的自身键；不含原型链属性 |
| 数组越界 / 稀疏 | 越界访问返回 `undefined`；对 `arr.length` 赋值会截断 / 扩展，但不区分稀疏空洞（空洞读出 `undefined`，`0 in 稀疏数组` 会返回 `true`）。`arr[-1]` 等非索引键是普通自有属性，符合 ECMAScript |
| 内存管理 | 非移动标记-清扫回收器（在 `xt_alloc` 之后）：显式根、子系统根提供者与保守 C 栈扫描。单线程、stop-the-world；无移动/压缩与分代 |
| 函数 `arity` / 调用参数个数 | 对本地可见函数的直接调用由默认[语义检查](../implemented/checker.md)校验（`TS4004`）；通过属性、导入、展开实参或重新赋值后的绑定发起的调用不校验。`fn.length` 报告声明的 arity |
| `async` / `await` | 已在栈式协程上真实挂起；`await` 总会排入一次微任务（非 Promise 与已 settle 的 Promise 也一样），因此与 pending `.then` 回调的交错顺序符合规范。顶层 `await` 会阻塞事件循环等待，而不是让出模块主体。`fs/promises` 与 `fetch` 把阻塞工作 offload 到工作线程池（默认 4 个，可用 `UV_THREADPOOL_SIZE` 配置）并在 reactor 上 settle。异步生成器可在 `await` 与 `yield` 处挂起，`for await...of` 每次迭代等待一步 |
| Promise 组合子的 settle 时机 | `race` / `any` 按迭代顺序等待条目，而不是谁先 settle 谁胜出，因此 `race([slow, fast])` 会以 `slow` 结束。`allSettled` 会把仍在 pending 的条目本身记入 `value` / `reason`，而不是等待它 settle。`all` / `race` 中某个 pending 条目 reject 时，异常会从调用处抛出，而不是让返回的 promise reject |
| 未处理的 rejection | 在程序结束时才报告，而不是在当轮 tick 结束时：无人观察的 rejection 会在事件循环排空后打印并使进程以状态码 1 退出，因此长期运行的进程（如服务端）会一直运行到退出，稍后补挂的处理函数也仍会抑制该报告。Node 在微任务队列排空后立即抛出致命错误 |
| 异步生成器清理 | `for await...of` 提前退出时不会调用迭代器的 `return()`。异步生成器中的 `yield*` 也会 await 异步可迭代对象。在挂起的 `yield` 处调用 `.return()` 会直接完成而不执行 `finally`（与同步生成器相同的限制） |
| `super` | `super.x` / `super[x]` 从当前执行类的父级持有者读取（实例方法中是父原型，`static` 方法或静态块中是父构造函数），因此任意继承深度都正确 |
| `Error.stack` | 仅函数级帧：每帧为 `at 名称 (文件:行)`，行号取自函数声明（最内层帧会更新为错误构造处）；没有列号，生成器 / `async` 函数体不产生帧（它们会切换栈） |
| 模块实时绑定 | 命名空间导入与导入绑定为快照（见[模块系统](./modules.md)） |
| `import.meta` | ✓ `import.meta.url` / `.dirname` / `.filename`，由可执行文件路径解析；`.build` 报告 `{ compiler: "xbintsc", version, target }` |
| Worker | worker 是独立的**进程**而不是线程：值通过结构化克隆复制、从不共享，`postMessage` 的 transfer 列表按复制处理，worker 脚本就是当前二进制（`import.meta.filename` 加 `isMainThread`） |

> 数字格式化、宽松相等、`+` / 关系运算 `ToPrimitive`、整链可选链、`finally` 提前退出、对象键顺序等均已对齐 Node，并由差分测试覆盖，故不再列为偏差。
