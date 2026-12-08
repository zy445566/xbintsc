# 模块系统

> 属于[已实现语法与功能](../implemented.md) · [English](../../implemented/modules.md)

实现位置：`src/parser/modules.ts`（语法）、`src/driver/bundler/`（模块图、
解析与资产类型）、`src/driver/frontend.ts`（`parseEntry`）。

## 语法

- `import default, { named } from "..."`、`import * as ns from "..."`（相对模块的命名空间导入会降级为合成对象字面量；扩展模块如 `path` 亦已支持）、`import "./side-effect"`、`import type`
- `export default`、`export { a as b }`、`export *`、`export * as ns from "..."`、`export =`
- `import`、再导出与 `import()` 上的 import attributes（`with` / `assert`），见下

## Import attributes

- 语法：`import x from "./x" with { type: "json" }`、旧式 `assert { … }`、
  `export … from "./x" with { … }`，以及 `import("./x", { with: { … } })`。
  重复的属性键是解析错误；动态 import 的选项对象在构建时读取。
- `type` 的值决定加载器，也决定说明符没有后缀时探测哪个后缀 ——
  `import config from "./config" with { type: "json" }` 会加载 `config.json`，
  即使旁边存在 `config.ts`。

| `type` | 默认导出 | 无后缀说明符探测的后缀 |
| --- | --- | --- |
| `json` | 解析后的 JSON 值 | `.json` |
| `text` | 文件文本（`string`） | `.txt`、`.text`、`.md`、`.html`、`.htm`、`.css`、`.svg`、`.xml`、`.csv`、`.log` |
| `css` | 样式表文本（`string`） | `.css` |
| `bytes` | 文件字节（`Uint8Array`） | `.bin`、`.dat`、`.wasm` |
| `wasm` | 二进制（`Uint8Array`） | `.wasm` |

- 文件会嵌入可执行文件，运行时不再读磁盘。
- `.json` 与 `.wasm` 不带属性也能导入（由后缀决定）。显式 `type` 优先于
  按后缀注册的资产加载器，因此 `"./page.html" with { type: "text" }` 嵌入页面
  源码，而不是 gui 的 HTML 模块。
- 一个文件只有一个模块形态：一处按 JSON、另一处按文本导入会报错。未知的
  `type` 值会报错并列出支持集合；`type` 之外的属性名会被忽略。
- `css` 返回样式表文本。xbintsc 没有 `CSSStyleSheet`，因此不会构造它
  （见[未实现：模块系统](../unimplemented/modules.md)）。

## 运行时语义

- `import` / `export` 的**运行时语义**由 `src/driver/modules.ts` 在驱动层完成：递归解析相对依赖**以及裸名称的 `node_modules` 包**（遵循 `exports` / `module` / `main` 与包子路径），按模块前缀重命名顶层符号、改写引用，合并为单文件后重新绑定。
- 包可以是 ESM 或 CommonJS：`node_modules` 内的 CJS 文件会获得合成的 `module` / `exports`，`require` 调用被降级为依赖的导出对象，静态识别出的导出对 ESM 导入方可见；`node_modules` 之外的 `require()` 仍报错并提示改用 `import`。循环依赖报错。
- `.js` 系列说明符解析到对应 `.ts` 源码；省略后缀时优先 TypeScript 后缀而非同名的 JavaScript 文件；纯 `.js` / `.jsx` / `.mjs` / `.cjs` 源码也可直接打包。
- 导入绑定与命名空间成员是模块求值时的快照（无实时绑定）—— 见[未实现：模块系统](../unimplemented/modules.md)。
- 纯类型导入与再导出（`import type { T } from "..."`、`import { type T } from "..."`、`export type { T } from "..."`）会被擦除，**不构成模块依赖边**：目标模块不会被加载或打包，模块之间的纯类型循环也不属于循环依赖。若需要仅求值一个模块而不绑定名字，请使用副作用导入（`import "./mod"`）。

## 延迟求值

- `gui` 的 `.html` 资产加载器用合成的 `__xt_deferred_module` 绑定标记内联
  `<script>` 主体与 `<script src>` 文件的相对 import。bundler 会把该模块及其
  本地 import 图包装成返回各自导出的函数，生成的脚本在 `loadHTML` 之后调用它们
  （`__xt_defer` 对每个模块做记忆化）。这与浏览器的模块脚本一致：文档就绪后才
  求值 import 图。
- 两种脚本写法使用同一套拆分逻辑：顶层 `import`/`export … from` 语句被提升进
  生成模块，`export` 修饰符被去掉，因此裸说明符或 `node:` 说明符与普通模块
  import 一样链接。
- 同时被普通（非标记）import 引用的模块保持立即求值，并获得一个返回已初始化
  导出的薄包装。
- 函数声明与简单顶层 `const`/`let`/`var` 的绑定会*提升*到 wrapper 之外，wrapper 按源码
  顺序给它们赋值。这样模块循环才能在对模块体执行前调用依赖的函数（对这类函数的 import
  直接引用其最终名字，而不是复制成别名）。顶层含解构、`class` 或 `enum` 的模块仍把
  所有声明留在 wrapper 内，因此循环调用它们的函数仍会拿到 `undefined`。
- 同一条机制有两个触发点。HTML 页面里 `<script src>`（或内联脚本）的 import 会带上
  `__xt_deferred_module` 标记，脚本在 `loadHTML` 之后由引擎执行时调用该标记；字面量
  `import("…")` 则在 import 处直接调用同一个 wrapper。两者都只求值一次（`__xt_defer`
  按模块 id 记忆），wrapper 语义完全一致——函数提升、`export * as` 绑定、模块循环在两种
  触发方式下表现相同。两者的调用最终都进入同一个运行时助手（`xt_defer_module`，bundler
  以裸全局调用的形式发射它），区别只在*谁*触发求值：脚本由引擎决定时机，`import("…")`
  由程序自己决定。
- 包装体是同步的：延迟脚本模块中的顶层 `await` 不受支持。

## import.meta

- `import.meta.url` / `.dirname` / `.filename`，由正在运行的可执行文件路径解析。
- `import.meta` 同时是一个对象值：`const meta = import.meta` 与
  `import.meta?.build` 读到的是同一个稳定对象，因此对命名空间（以及 `.build`）的
  可选链行为与 Node 一致。
- `import.meta.build` —— 生成本可执行文件的编译器信息：
  `{ compiler: "xbintsc", version, target }`，其中 `target` 为
  `<平台>-<架构>`（例如 `win32-x64`）。两个值由代码生成器在构建时写入二进制，
  绝不读取环境变量，因此同一版本编译同一份源码的产物保持可复现。在 Node 或其他
  工具链下该属性为 `undefined`，所以它是安全的"是不是 xbintsc 编译的"探测：
  `if (import.meta.build?.compiler === "xbintsc") { ... }`。

## 动态 `import()`

- **字面量**说明符是静态边：模块被打包，调用解析为它的命名空间对象。
- **计算出来**的说明符在运行时无法加载模块（编译产物没有模块加载器），但构建时链接进来的模块是已知的：`import(<表达式>)` 会解析到任一已启用扩展模块的命名空间，裸名称与 `node:` 前缀两种写法都接受——`const fs = await import("node:" + "fs")`。其他说明符会以带说明符名字的错误拒绝。

## 扩展模块

- 扩展模块（如 `fs`）可通过裸名称或 `node:` 前缀的 `import` 引入，并解析到运行时入口；见[扩展机制](./extensions.md)。
