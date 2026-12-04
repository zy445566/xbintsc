# LLVM IR 代码生成（Codegen）

> 属于[已实现语法与功能](../implemented.md) · [English](../../implemented/codegen.md)

实现位置：`src/codegen/llvm.ts`

- 生成 LLVM IR 文本（`.ll`），无需自建寄存器分配（依赖 `alloca` + mem2reg）。
- 语句 / 块边界值放在 `alloca`；条件与短路运算物化为临时槽，不使用 `phi`。
- 属性读取按源码位置生成内联缓存：每个访问点拥有一个零初始化的 `[8 x i64]` 全局（`@ic.N`），传给 `xt_get_ic`。缓存保存四个 `(shape, 属性下标)` 槽，并按 FIFO 填充——真实调用点往往是多态的（一个辅助函数被多个 three.js 类共用、通用的布局代码），单槽会让这些位置几乎每次都未命中并付出完整查找代价。普通对象带有驻留的隐藏类 shape（`xt_shape`，`(parent, key)` 转移树），命中时只需比较 shape 指针并校验一次键，无需线性扫描属性表。插入/删除属性以及整数键重排会重建或转移 shape，从而使旧缓存失效；数组、函数与容器回退到 `xt_get`。
- 属性**写入**也有同样的按位置缓存：每个 `obj.name = value` 拥有一个 `[8 x i64]` 全局（`@st.N`），传给 `xt_set_ic`。命中时比较接收者的 shape 与槽位键，直接写入值字段；未命中（新属性、删除、访问器、冻结对象、宿主视图、数组、类型化数组）走 `xt_set`，并在该键最终成为自有数据属性时回填缓存。这样每次热写入都不再做自有属性线性扫描、继承 setter 遍历和类型化数组种类探测。
- shape 还带有一张惰性构建的“键 → 属性下标”表（`xt_shape_lookup`，仅在布局至少有 8 个键时创建，并由同一布局的所有对象共享），因此缓存未命中是 O(1) 哈希查找，而不是扫描属性数组。shape 链的顺序**就是**属性顺序，这正是该下标可以直接当作对象槽位使用的原因。
- 固定参数个数的 `Math.<fn>(...)` 直接降级为对应的运行时入口（`xt_math1_floor`、`xt_math2_imul`、`xt_math0_random` 等），不再经过 `xt_math_call(name, argc, argv)`：名字和参数个数在编译期已知，参数直接通过寄存器传递，运行时省去名字分派与参数数组。其余形态（展开实参、参数个数不符、`min`/`max`、`Math` 一等别名）仍走 `xt_math_call`，后者按名字首字节分派，而不是线性 `strcmp` 链。
- shape 转移按属性键的**文本**驻留，而不是按持有该键的字符串对象地址：`xt_shape_transition` 对字符串字节做哈希并按值比较键。运行时构造的键——类型化数组的 `byteLength`、DOM 句柄的 `length`、`obj["k" + i]`——都是字节相同的新字符串，因此按指针驻留会在每次插入时新建一个 shape；超过 1.6 万的驻留上限后，新对象干脆没有 shape，两个内联缓存对整个程序静默失效（一个 1.4 MB 的打包页面因此驻留了 26 万+ 个转移，并在关卡初始化上花了约一分钟）。表有 4096 个桶、最多驻留 262144 个转移；`XT_SHAPE_TRACE=1` 会随增长报告计数，使超出预算的页面可见，而不是仅仅变慢。
- 元素访问 `obj[key]` 直接内联进 IR（`calls/element-inline.ts`），不再是一次运行时调用。生成的快路径先把键限定为规范数组索引（整数、`0 .. 2^32-2`，因此 `ta[1.5]`、`ta[-1]` 仍是普通属性访问），然后直接从容器头部读出实时的 `length`/`items`（类型化数组视图则读 `view_bytes` 与元素种类）并自行完成元素读写；字符串、`Map`、宿主视图、越界索引以及整数类型化数组的**写入**（需要 `ToUintN`/`ToIntN` 取模回绕）一律跳到 `xt_get_element` / `xt_set_element`，语义与运行时完全一致。字段偏移定义在 `layout.ts`，并由 `tests/codegen/element-layout.test.ts` 用 `offsetof` 与 `runtime/rt_internal_objects.h` 对拍。在此之前，每次元素访问都是一次 clang 无法内联的调用（没有 LTO），类型化数组元素访问比普通数组慢约 50 倍。
- 方法调用 `obj.name(...)` 携带一个四字单态内联缓存（`@mt.N`），传给 `xt_call_method_ic`：命中时比较接收者的原型值与 holder 的 shape，重新读取缓存槽并以其**当前值**作为 `this` 调用，因此方法被重新赋值/删除/新增都能立即观察到。原型方法命中还会用 `cache[3]` 校验接收者自身的 shape：如果之后加了同名自有属性（three.js 的 `Euler._onChangeCallback` 就是如此），它会遮蔽原型方法，此刻必须未命中并走完整分派。其余情况（内建方法、Map/Set、宿主视图、更深的原型链、getter、非函数值）走完整的 `xt_call_method` 分派。这去掉了数值代码里每次调用的解析遍历（此前约为 V8 调用的 26 倍）。
- 数值运算符保留内联双精度快路径；数值字面量操作数跳过标签检查。若条件表达式本身是比较、`in`、`instanceof` 或 `!`，其值已经是布尔标签，代码生成用 `icmp eq i64 value, XT_TRUE` 代替调用 `xt_truthy`（热循环条件因此少一次调用）。
- 控制流：`if` / `while` / `do` / `for` / `for...of` / `for...in`，`switch`，`try/catch/finally`，`break` / `continue` / `return`。
  - `for...of` 与展开通过 `xt_iter_open` → `xt_iter_has` / `xt_iter_value` 迭代数组、字符串、类型化数组、`Map`、`Set`、生成器以及任何暴露 `[Symbol.iterator]()` 的对象（`Map` 产出 `[key, value]` 对）；非可迭代值抛出 `TypeError`。数组还暴露稳定的 `Array.prototype[Symbol.iterator]`，调用后返回带 `next()` 且自身可迭代的迭代器对象。
  - `switch` 以严格相等逐 `case` 测试，命中后执行并在 `break` 前穿透。
  - `try/catch/finally` 通过运行时 `_setjmp` 帧实现：`xt_try_enter` 入栈、`_setjmp` 捕获、`xt_throw` 长跳转；IR 会把调用方的帧地址（`@llvm.frameaddress(0)`）作为 `_setjmp` 的第二个参数传入，与 clang 编译 MSVC 时的降级方式一致：Windows UCRT 的 `_setjmp` 会把这个帧存入 `_JUMP_BUFFER.Frame`，`longjmp` 再交给 `RtlUnwind` 执行栈展开；若不传该参数，`longjmp` 会展开到错误目标（`STATUS_BAD_FUNCTION_TABLE`）。使用 `_setjmp` 而非导出的 `setjmp` 符号，因为后者的 Windows ABI 是不兼容的双参数例程。含 `try` 的函数会强制局部变量驻留内存（内联汇编逃生点）以保证长跳转后值不丢失。
  - `for...in` 复用 `xt_object_keys` 枚举键（数组 / 字符串得到字符串下标）。
  - 被闭包捕获的 `let` / `const` 绑定每次迭代使用新盒子：`for` 头部每轮、每个 `for...of` / `for...in` 值、每个块（循环体、`try` / `catch` / `finally`）入口都会创建新盒子，因此闭包看到各自迭代的值。`var` 仍按 JavaScript 语义保持函数作用域共享。
- 表达式：
  - 标识符、数字、BigInt（任意精度）、字符串、模板、布尔、`null`、`undefined`、`arguments`
  - 算术 / 比较 / 逻辑 / 短路 / 条件 / 位运算 / 一元（含 `typeof` `void`）/ 前后缀增减 / 复合赋值 / 逻辑赋值
  - 数组字面量（含展开 `[...]`）、对象字面量（含简写 / 方法 / 对象展开 `{...obj}`）
  - 类型化数组、`ArrayBuffer`、`DataView`、`TextEncoder` / `TextDecoder`：见[类型化数组与二进制数据](./typed-arrays.md)与[字符串与文本](./strings.md)
  - 属性访问（含 `length` 特判、`Math` 常量）、元素访问、调用
  - 一等公民内建构造器（`const A = Array`、`const M = Map`、`const E = TypeError`、类型化数组）：裸引用下降为 `xt_builtin_constructor`，得到带 `name` / `length`、`prototype` 与静态成员（`A.isArray`、`A.from`、`M.prototype` 等）的缓存函数。通过别名调用或 `new` 会分派到同一运行时构造器，`x instanceof A` 沿共享原型链判断。
  - 可选链 `?.` / `?.[]` / `?.()`：以空值判断短路到 `undefined`
  - `delete`、`in`、`instanceof`
  - `this`（保存到函数 `%saved.this`；箭头函数从环境槽读）、`super`（`super.x` / `super(...)`）、`new`、`await`
  - 解构：绑定模式中的默认值（`const { a = f() } = o`）按分支生成，`f()` 只在属性为 `undefined` 时求值，绝不会提前执行
  - 闭包（箭头函数 / 函数表达式 / 函数声明）与捕获环境构建：捕获的是符号的**盒子**，因此闭包内的写入会作用到外层绑定。按名调用的函数声明会在调用点构建环境（`fn.captures` / `fn.capturesThis` 为真时不再走直接调用快路径），否则它会以空环境运行，把所有自由变量都读成 `undefined`。
- 类：构造器闭包 + 原型对象，存入 LLVM 全局（`@class.<id>`）；实例字段在构造器体前初始化；`static` 成员存于构造器属性包；`extends` 设置原型链；`super(...)` 通过**父类**原型上的隐藏 `__ctor` 调用。父类由当前定义的类决定（`getPrototype(getPrototype(@class.N))`），绝不由接收者推导：子类实例调用基类构造器时，沿着 `this` 走会解析到错的类，导致超过两层的继承链无限递归。
- `async` / `async function*`：闭包分别用 `xt_function_set_async` / `xt_function_set_async_generator` 标记，并在栈式协程上运行——见[异步、Promise 与生成器](./async.md)。
- 标准库调用统一走 `xt_call_method` / `xt_math_call` / `xt_object_*` 与各构造器的 `xt_*` 入口；完整表面见[标准库](./stdlib.md)。
- 全局字符串池（`@.str.N` 私有常量，UTF-8 转义）。
- 内置调用：`console.log` / `info` / `warn` / `error`、`Math.*`、`Object.*`、数组 / 字符串方法、全局函数、扩展 builtins（统一 `(argc, argv)` ABI）。
- `main` 入口（返回 0，调用模块函数，并在返回前 `xt_drain_microtasks`）。
- 未支持节点统一报 `UnsupportedFeature`，不会崩溃。


