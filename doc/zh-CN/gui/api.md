# GUI API

> 语言 / Language：[English](../../gui/api.md) | **简体中文**

> 属于 [GUI 扩展](../gui.md) 的一部分；引擎总览、锁定决策与路线图在那里。

## 面向 TS 的 API

```ts
import { createWindow, run, quit } from "gui";

const win = createWindow({ title: "Demo", width: 900, height: 600 });
win.setBackground("#14161c");
win.loadHTML(INDEX_HTML);              // 解析 HTML/CSS 并计算样式
win.on("ready", () => console.log("first frame presented"));
win.on("close", () => console.log("window closed"));

run();                                 // 驱动主循环，直到所有窗口关闭
```

窗口句柄上已实现的方法：`setTitle` / `setSize` / `loadHTML` /
`getHTML` / `setBackground` / `close` / `isOpen` / `on` / `off`，以及
`driver()`——它报告当前使用的 SDL_GPU 后端（`"vulkan"`、`"direct3d12"`、
`"metal"` 等，由 SDL 挑选设备支持的最佳后端）。`capture` / `capturePixels` /
`captureFrames` 见[窗口截图与连续帧](#窗口截图与连续帧)。同时也提供 Web 写法：
`addEventListener` / `removeEventListener` 接受标准的选项对象（`capture`、
`once`、`passive`、`signal`），`closed` getter 对应 `isOpen()`，因此按浏览器
API 编写的文档可以原样运行。

元素监听器支持同一组选项：`{ once }` 在首次调用后移除监听器，`{ passive: true }`
使 `preventDefault()` 变成无操作，`{ signal }`（来自 `new AbortController()` 的
`AbortSignal`）在 abort 时移除监听器，包括添加时就已经 abort 的信号。
`element.dispatchEvent(event)` 派发的就是**同一个**事件对象（身份可观察），并填充
`target` / `currentTarget` / `eventPhase`、记录路径供 `event.composedPath()` 使用。
`new Event(...)`、`new CustomEvent(...)`、`new MouseEvent(...)`、
`new KeyboardEvent(...)`、`new PointerEvent(...)`、`new WheelEvent(...)`、
`new FocusEvent(...)`、`new InputEvent(...)` 与 `new SubmitEvent(...)` 会保留 `init`
对象的全部字段（`detail`、`composed`、鼠标/键盘成员等）。窗口监听器接受同一组
选项（`capture` 参与监听器身份匹配；窗口投递没有捕获阶段）。

窗口导航是真实实现的：`scrollTo(x, y)` / `scrollTo({ left, top })` /
`scrollBy(...)` 移动页面视口（会按内容边界夹取，绘制与命中测试随之偏移），
`scrollX` / `scrollY` / `pageXOffset` / `pageYOffset` 报告偏移量。`focus()`
提升操作系统窗口并置位 `document.hasFocus()`，`blur()` 清除它。事件：
`ready`（首帧呈现后）、`load`、`close`、`resize`、`scroll`、`focus`、`blur`，
以及输入事件 `mousemove`、`mousedown`、`mouseup`、`click`、`wheel`、
`keydown`、`keyup`、`keypress`、`textInput`、
`compositionstart` / `compositionupdate` / `compositionend`、`beforeinput`、
`input`、`change`、`submit` 与 `reset`。

指针锁定通过 SDL 的相对鼠标模式实现：`element.requestPointerLock()` 返回
Promise，在锁定生效（并已触发 `pointerlockchange`）后 resolve；
`document.pointerLockElement` 是被锁定元素，`document.exitPointerLock()` 释放
锁定；宿主无法满足的请求会 reject 并触发 `pointerlockerror`。按下 `Escape` 或
窗口失焦会释放锁定。

由引擎调用的代码（元素/窗口监听器、定时器、动画帧、媒体事件）抛出的异常会被
当作页面错误，而不是终止进程：引擎在回调边界捕获它，并对齐浏览器接口。
`window.onerror` 收到 `(message, source, line, column, error)`，
`addEventListener("error", …)` 收到类 `ErrorEvent` 对象（`.message`、`.error`、
`.filename`、`.lineno`、`.colno`），无人观察的拒绝会变成
`unhandledrejection` 事件（也可通过 `window.onunhandledrejection` 设置，事件带
`.reason` / `.promise`）。默认日志写到 stderr；`onerror` 返回 `true` 或调用
`event.preventDefault()` 可抑制该日志。错误处理器自身抛错也只会被报告，不会关闭窗口。

`setSize` 会先结算请求，并在尺寸确实变化时同步触发一次 `resize`，因此不主动泵
SDL 事件的页面也能收到；后端随后针对同一尺寸的事件会被忽略。
`createWindow(options)` 除标题与尺寸外还支持：`{ title, width, height,
highDensity, resizable, borderless, alwaysOnTop, hidden, fullscreen, x, y,
opacity, maximized, minimized, headless, pixelRatio }`，它们会映射到对应的
SDL 窗口标志/调用，或改为创建无头页面。

## 无头页面

`createWindow({ headless: true, width, height, pixelRatio })` 返回普通的窗口句柄，
但不会创建原生窗口、GPU 表面或交换链。它不需要桌面会话或虚拟显示器。由于 SDL_GPU
选择后端时要求 SDL 视频子系统存在，引擎会先尝试正常视频驱动，初始化不了时再退回
SDL 不创建窗口的 offscreen 或 dummy 驱动。页面仍通过离屏 GPU 目标渲染，因此仍需要
可用的 Metal/Vulkan/D3D12 设备；这不代表会回退到软件渲染。GPU 初始化失败仍按
autotools 的跳过约定以状态码 77 退出。

这与隐藏窗口不同：`hidden: true` 会创建一个不显示的原生窗口，`headless: true`
根本没有可显示的原生窗口。两者同时使用会被拒绝；`borderless`、`fullscreen`、
`x`、`opacity`、`minimized` 等窗口外观选项也会被拒绝；`highDensity` 在无头模式
下被忽略。`width`、`height` 是 CSS 视口尺寸，`pixelRatio`（默认 1，范围 `(0, 16]`）
是固定的输出缩放。`devicePixelRatio`、截图和帧尺寸都使用它，不再跟随显示器密度。

同一个句柄上的页面方法（`loadHTML`、`setSize`、`document`、事件、`sendEvent`、
`capture`、`capturePixels`、`captureFrames`、`close`）照常工作。`setSize` 会立即
调整视口，因为没有窗口管理器需要协商。页面焦点和失焦仍可改变
`document.hasFocus()`，但不会抬起系统窗口。原生对话框、指针锁定和其他要求系统
窗口的操作不会产生原生效果。必须在页面代码读取全局 `window` 之前创建无头窗口：
隐式创建的窗口始终是原生窗口，之后再用 `headless: true` 不能把它变成无头页面。

`window.confirm(message)` / `window.prompt(message, defaultValue)` 不会再丢弃
参数：设置 `XT_GUI_DIALOGS=1` 且存在窗口时显示原生消息框；否则把消息写到 stderr
并返回文档化的默认值（`confirm` → `false`，`prompt` → `defaultValue` 或 `""`）。

在 Windows 上，GUI 程序会被链接为 **Windows 子系统**可执行文件，因此启动时不会闪出控制台
窗口；这也意味着从资源管理器启动时 stdout/stderr 无处可去，调试时可在
`xbintsc.config.json` 里设置 `app.console: true` 保留控制台子系统。

没有可用 GPU 的宿主无法运行显示、隐藏或无头页面。当原生窗口所需的 SDL 视频驱动
无法打开，或无法创建 Metal/Vulkan/D3D12 设备时，引擎会打印原因并以状态码 **77**
退出——这是 autotools 的“跳过”约定，CI 与脚本因此可以区分“这台机器没有 GPU”和
“程序失败”。此后若窗口仍
无法打开（SDL 窗口或 GPU claim 错误），`createWindow` 会抛出 JavaScript `Error`，
而不再返回 `undefined` 句柄、让下一行以 `Cannot read properties of undefined` 失败。

如果无头进程只能使用 offscreen 或 dummy 视频驱动，该进程之后不能再创建原生窗口；
需要同时使用两种窗口时先创建原生窗口。宿主能正常初始化显示驱动时不受此限制。

触发的事件：
`ready`（首个呈现帧之后）、`load`、`close`、`resize`，以及输入事件
`mousemove`、`mousedown`、`mouseup`、`click`、`wheel`、`keydown`、`keyup`。

## 浏览器全局

从 Web 迁移过来的页面很少只用到 `createWindow`。启用 `--ext gui` 后，运行时同样提供
这类移植需要的那一层浏览器接口，程序不必自己声明：

```ts
const ctx = new AudioContext();            // 也可 window.AudioContext
ctx.createGain().connect(ctx.destination);
document.querySelector("#start").addEventListener("click", () => {});
console.log(navigator.userAgent, window.innerWidth, location.href);
requestAnimationFrame(frame);
```

| 全局 | 取值 |
| --- | --- |
| `window`、`self` | 最近打开的窗口句柄（若程序尚未创建窗口，会隐式打开一个），因此 `window.innerWidth`、`window.addEventListener`、`window.setTimeout`、`window.localStorage`、`window.location`、`window.devicePixelRatio`、`window.matchMedia` 都可用 |
| `document` | 该窗口的 document 句柄 |
| 裸 window 成员 | 浏览器的全局作用域其实就是 window，因此 `innerWidth`、`innerHeight`、`outerWidth`、`outerHeight`、`devicePixelRatio`、`location`、`screen`、`scrollX`/`scrollY`、`addEventListener`/`removeEventListener`/`dispatchEvent`、`setTimeout`/`clearTimeout`/`setInterval`/`clearInterval`、`queueMicrotask`、`focus`/`blur`、`scrollTo`/`scrollBy` 不带 `window.` 前缀也能用。每一项都是从 window 上实时读取成员（`xt_get(window, name)`；调用走 `xt_call_method`），所以 `innerWidth` 会跟随窗口尺寸变化，`location.href` 仍是真实对象。`screen` 描述的是显示器（`width`/`height`/`availWidth`/`availHeight`/`colorDepth`/`pixelDepth`/`orientation`），不是窗口 |
| `navigator` | `userAgent`（以 `xbintsc` 结尾的桌面 Chrome 字符串）、`platform`、`vendor`、`language(s)`、`hardwareConcurrency`、`maxTouchPoints`、`onLine`、`vibrate()` |
| `localStorage` | 内存中的 `getItem` / `setItem` / `removeItem` / `clear` / `key` / `length` |
| `AudioContext`、`webkitAudioContext` | 带真实混音器与解码器的 Web Audio 图（见下） |
| `fetch(input, init)` | 核心运行时的 HTTP/1.1 客户端，GUI 程序同样可用：支持 `http://` 与 `https://`（后者链接可选的 `tls` 特性）、本地 `file://` 与相对路径；响应整体缓冲。见[已实现的 fetch](../../implemented/fetch.md)。 |
| `Event`、`CustomEvent`、`ProgressEvent`、`MouseEvent`、`KeyboardEvent`、`PointerEvent`、`WheelEvent`、`FocusEvent`、`InputEvent`、`SubmitEvent` | 事件构造器；`init` 参数按原样保留（`detail`、`composed`、鼠标/键盘字段等） |
| `AbortController`、`AbortSignal` | 真实的 controller/signal 对，用于 `{ signal }` 移除监听器，支持 `abort()`、`aborted`、`reason`、`onabort` 与 `throwIfAborted()` |
| `MutationObserver` | 真实的构造器，但观察者是**惰性**的：`observe(target, options)`、`disconnect()`、`takeRecords()`（始终返回 `[]`）都存在，只是引擎不排队任何变更记录，回调永远不会触发。打包器会无条件装上它——Vite 的 `modulepreload` polyfill 在页面启动前就执行 `new MutationObserver(…).observe(document, …)`——名字或方法缺失会让整个脚本以 `TypeError` 中止（见[已知问题](./known-issues.md)） |
| `HTMLCanvasElement`、`HTMLImageElement`、`WebGLRenderingContext`、`WebGL2RenderingContext`、`WebGLBuffer`/`WebGLTexture`/`WebGLShader`/`WebGLProgram`/`WebGLFramebuffer`/`WebGLRenderbuffer`/`WebGLUniformLocation`/`WebGLActiveInfo`/`WebGLVertexArrayObject`/`WebGLSampler`/`WebGLQuery`/`WebGLSync`/`WebGLTransformFeedback` | 真实的构造函数值。`canvas.getContext("webgl")` 与 `getContext("webgl2")` 返回 GPU 上下文（见 [WebGL](./webgl.md)）。 |
| `ImageBitmap`、`createImageBitmap(source)` | 由已解码像素支撑的不可变位图（`<img>`、`<canvas>`、`<video>` 帧、`OffscreenCanvas` 与 `ImageData` 形状）；promise 立即 settle，`texImage2D` 可直接接受该对象 |
| `OffscreenCanvas` | 真正的 2D 离屏位图，带 `getContext("2d")`、`width`/`height`、`transferToImageBitmap()` 与 `convertToBlob()`；`canvas.transferControlToOffscreen()` 会把元素位图交给它（见 [Canvas](./canvas.md)）。离屏 WebGL 上下文不提供。 |
| `ImageData`、`XRWebGL*`、`Request`、`Headers`、`Response`、`DOMParser` | `typeof` 探测返回 `"undefined"`（没有 XR、DOM 解析器或流式后端），让页面走自己的“不支持”分支，而不是调用空壳。`fetch` 仍然可用，并返回 response 形状的对象，但没有 `Response` 构造函数，且 `response.arrayBuffer()` 目前返回字节数组而不是 `ArrayBuffer`；`ReadableStream` 等 Web Streams 类来自核心运行时。Three.js 页面在本后端上使用真实渲染器（见[已知问题](./known-issues.md)）。 |
| `VideoFrame`、`OfflineAudioContext`、`Float16Array` | 媒体/three.js 特性探测所期望的名字。`VideoFrame` 是真实的构造函数值，因此 `frame instanceof VideoFrame` 安全地得到 `false`，而不是抛 `TypeError`；`OfflineAudioContext` 能构造出对象，但背后没有离线渲染器（离线渲染音频仍需 `AudioContext`）；`Float16Array` 是 `undefined`，因此 `typeof Float16Array < "u"` 会走降级分支（运行时没有 16 位浮点元素类型） |
| `requestAnimationFrame` / `cancelAnimationFrame` | 排入窗口的动画帧列表，见[运行时集成](./runtime.md) |
| `alert` / `confirm` / `prompt`、`matchMedia`、`getComputedStyle`、`escape` | 宿主实现。`matchMedia` 返回**实时**列表（按查询缓存）：`matches` 在窗口尺寸变化时重新求值，翻转时触发 `change` 监听器。`confirm`/`prompt` 仅在 `XT_GUI_DIALOGS=1` 时使用原生对话框，否则把消息写到 stderr 并返回文档化的默认值（Annex B `escape` 按 UTF-16 码元编码，与 `decodeURIComponent(escape(bytes))` 一致） |

`getElementById` / `querySelector` 在 `loadHTML` 之前也能回答：此时得到的是**挂起**句柄，
首次使用时才绑定到真实节点，因此在模块初始化阶段缓存 `document.querySelector("#id")`
的页面依然可用。页面解析完成后未命中则回答 `undefined`，与浏览器一致。

### Web Audio

`new AudioContext()` 会构建**真正参与混音的音频图**：`runtime/ext_gui/audio_mixer.cpp`
以 48 kHz 立体声 float、128 帧为一个渲染量子进行混音，每个节点对多路输入求和；
首次 `start()`/`resume()` 会尽力打开默认 SDL 播放设备（无头环境下保持静音但仍在渲染）。
音频在 SDL 音频线程上基于原生状态渲染，页面无须自行驱动，音频线程也不会触碰任何运行时值。

已实现的节点：`createGain`、`createOscillator`（sine、square、sawtooth、triangle）、
`createBufferSource`（buffer、loop、loopStart/loopEnd、playbackRate/detune）、
`createBiquadFilter`（lowpass、highpass、bandpass、lowshelf、highshelf、peaking、notch、allpass）、
`createDynamicsCompressor`、`createStereoPanner`、`createConstantSource`、
`createDelay(maxDelayTime)`、`createWaveShaper`（`curve`、`oversample`）、
`createConvolver`（`buffer`、`normalize`）、`createAnalyser`（`fftSize`、`frequencyBinCount`、
`smoothingTimeConstant`、`minDecibels`/`maxDecibels` 及四个 `get…Data` 方法）、
`createPanner`（`positionX/Y/Z` 与 `orientationX/Y/Z` 是 AudioParam，另有距离/锥角属性与
`setPosition`/`setOrientation`）、`createMediaElementSource`、`createMediaStreamSource`，
以及带九个 AudioParam 的 `context.listener`。`connect` 返回目标节点，因此可链式连接
（`src.connect(gain).connect(ctx.destination)`）；`disconnect()` / `disconnect(target)`
会更新原生图；`start(when, offset, duration)` / `stop(when)` 按图的时钟生效。
列表之外的节点（`createChannelSplitter`、`createChannelMerger`、`createPeriodicWave`、
`createIIRFilter`、`createScriptProcessor` 等）不提供，其方法就是缺失的。

卷积器是**分块 FFT** 卷积（128 帧一块、256 点变换），因此一两秒的混响脉冲响应也能承受；
`normalize`（默认）会把响应缩放到「白噪声输入电平不变」。1.4 秒响应约占实时 10%，2.2 秒约 18%。
分析器使用规范中的 Blackman 窗与分贝映射，`smoothingTimeConstant` 是跨调用的滑动平均。
声像器按 `context.listener` 做等功率声像，并支持 linear/inverse/exponential 距离模型与锥角衰减；
`panningModel = "HRTF"` 会被接受但走同一条等功率路径（引擎不带 HRIR 数据集）。
两个媒体源是**合法的静音节点**——引擎没有采集或媒体元素音频管线，所以它们静音而不是缺失。

图变更（`connect`、`start`/`stop`、效果节点设置）以及所有 `AudioParam` 调度现在都改为
**排队**，不再直接获取 mixer 的渲染锁：页面把命令追加到 FIFO，音频线程在下一个量子边界
持锁批量应用。一次卷积混响会让单个 128 帧量子耗时数毫秒，因此页面若直接取锁，每帧的
`gain.value = …` 都要等当前量子渲染完——在每帧都调度声音的场景里，这是主线程音频开销的
最大来源。命令顺序保持不变（参数更新与图变更共用一个 FIFO）；`AudioContext.currentTime`
是原子读取，`AudioParam.value` 读取前会先清空队列，因此 getter 能看到刚写入的值。
音频线程尚未插入的节点是例外：对它的参数写入直接作用于 pending 节点（`AudioParam.value`
正是读取这张表），因为在没有音频设备的宿主上——无头 CI，或在第一次 `start()` 之前就
建好图的程序——没有任何线程会去清空这个 FIFO。

性能分析时可用两个环境变量把音频开销拆开：`XT_GUI_AUDIO_SILENT=1` 渲染静音但保留时钟与
锁（用于区分 mixer 的 DSP 开销与页面的 Web Audio 调用），`XT_AUDIO_PROFILE=1` 在退出时
打印音频线程的墙钟时间、取锁等待、渲染占比与最坏量子（stderr 上的 `xt_audio: …`）。

每个 `AudioParam` 都有实时 `value`，以及 `setValueAtTime` / `linearRampToValueAtTime` /
`exponentialRampToValueAtTime` / `setTargetAtTime` / `cancelScheduledValues` /
`cancelAndHoldAtTime`。自动化时间线**逐采样**求值，因此页面空闲时斜坡仍会继续推进；
`currentTime` 随渲染量子前进。

`createBuffer(channels, length, sampleRate)` 返回的 AudioBuffer 的
`getChannelData(i)` 是真正的 `Float32Array`，可以用代码逐样本填充。
`decodeAudioData(bytes)` 返回解码后的 AudioBuffer Promise：WAV（PCM 8/16/24/32 位、
IEEE float 32/64、A-law 与 µ-law）由引擎自身解码；MP3、AAC/M4A、Vorbis、Opus 与 FLAC
需要可选的 `media` 链接特性（程序调用 `decodeAudioData` 时自动选中），以其中的
FFmpeg 解码器作为回退。
`bytes` 可以是 ArrayBuffer、类型化数组、Node `Buffer`，或 `fs.readFileSync`
返回的原始字节字符串（本运行时没有专门的二进制类型，而该字符串的存储正是文件字节）。
解码结果会重采样到上下文的 48 kHz，因此 `buffer.sampleRate` 与
`context.sampleRate` 一致；若没有可用的解码器，Promise 会以 `EncodingError` 拒绝。

`resume()` / `suspend()` / `close()` 控制设备与 `state` 属性；`sampleRate` 为 48000，
与媒体解码器一致。

测试与诊断可以创建**离线**上下文同步渲染：

```ts
const ctx = new AudioContext({ __offline: true });
// … 构建音频图并启动音源 …
const samples = ctx.__render(480);   // 交错立体声 Float32Array
```

这个私有钩子不会打开设备，也不属于 Web Audio API；`tests/e2e/gui-audio.test.ts`
用它来固定混音数学。

输入处理器接收单个负载对象（生命周期处理器不接收任何参数）：

```ts
win.on("click", (e) => console.log(e.x, e.y, e.button, e.target));
win.on("wheel", (e) => console.log(e.deltaX, e.deltaY));
win.on("keydown", (e) => console.log(e.key, e.code, e.ctrlKey, e.shiftKey));
```

`document.addEventListener("keydown", handler)` 会在事件从聚焦元素或 `<body>`
冒泡后收到同一个事件，早于 window 监听器。`code` 是物理键并采用浏览器写法
（`"KeyW"`、`"ArrowUp"`、`"Space"`）；`key` 是产生的值（`"w"`/`"W"`、
`"ArrowUp"`、`" "`）。见 [input.md](./input.md)。

| 字段 | 事件 | 含义 |
| --- | --- | --- |
| `x`、`y` / `clientX`、`clientY` | pointer、wheel | 相对于视口的逻辑像素 |
| `movementX`、`movementY` | pointer | 距上一次事件的原始位移（指针锁定瞄准用）；按键事件为 `0` |
| `button` | pointer | `0` 左键、`1` 中键、`2` 右键（移动时为 `-1`） |
| `clicks` | pointer | 操作系统报告的点击次数 |
| `deltaX`、`deltaY` | wheel | 滚动量（`deltaY` 为正表示向下） |
| `key`、`code` | keyboard | 浏览器 `KeyboardEvent` 写法：产生的值与物理键 |
| `repeat`、`ctrl`、`shift`、`alt`、`meta` | keyboard | 修饰键（旧版 DOM 写法） |
| `ctrlKey`、`shiftKey`、`altKey`、`metaKey` | keyboard | 修饰键（现行 DOM 写法） |
| `data` | composition | 预编辑文本（`compositionstart`/`update`/`end`） |
| `text` | `textInput` | IME/键盘布局实际产生的文本 |
| `target` | pointer、wheel | 该点下最深的元素，表示为类 CSS 描述符（`div#main.card`），可能缺省 |

## 窗口截图与连续帧

窗口句柄可以返回当前页面的像素，不需要让窗口可见或抢到前台：

```ts
const png = await win.capture();             // PNG 文件字节（ArrayBuffer）
const shot = await win.capturePixels();      // { width, height, format, data }
const stream = win.captureFrames({ fps: 30 });
const reader = stream.getReader();
const { value: frame } = await reader.read();
await reader.cancel();
```

- `capture()` 兑现为包含 PNG 的 `ArrayBuffer`。`capturePixels()` 兑现为
  `{ width, height, format: "rgba8", data: ArrayBuffer }`。两者都取调用之后第一个
  完整渲染的帧：调用前的 DOM 修改会包含在画面里；在动画回调里发起的请求在该回调
  结束后处理，不会重入渲染器。隐藏、最小化或被遮挡的窗口使用同一路径；截图不会
  显示、抬起或聚焦窗口。
- 尺寸是页面视口的物理像素。截图返回窗口会显示的 RGBA8 画面，不包含系统标题栏、
  边框、鼠标指针或音频。像素从左上角开始逐行排列，行间没有填充；颜色按 sRGB 编码，
  alpha 不做预乘。PNG 使用的就是这份像素。引擎能把受支持 GPU 后端使用的 8 位
  RGBA/BGRA 窗口目标规范化；后端没有可读取的目标时会明确拒绝请求。
- 每个结果都拥有自己的 `ArrayBuffer`；之后的帧、缓冲区复用和关闭窗口都不会改变
  已经返回的字节。并发请求各自得到一份副本。窗口已关闭、GPU 不可用或渲染失败时
  Promise 拒绝，而不会返回上一帧或空帧。
- `captureFrames({ fps })` 返回拉取驱动的 `ReadableStream`，不是 `MediaStream`。
  每个值是原始 `rgba8` 帧，字段与 `capturePixels()` 相同，另有 `timestamp`
  （毫秒，与 `requestAnimationFrame` 使用同一时钟）和每条流递增的 `sequence`。
  `fps` 默认 30，是相邻帧之间的最小间隔，并不保证帧率。一次 `read()` 只请求一帧，
  所以慢消费者跳过时间，不会积压队列。`reader.cancel()` 停止取帧但不关闭窗口；
  关闭窗口会让仍在使用的流报错。它供视频编码器或管道消费，本身不是已编码的视频格式。

截图使用 GUI 合成器的同一份绘制结果，所以文字、CSS、图片、Canvas 2D、WebGL 和视频帧
与屏幕内容一致。请求会为静止窗口或隐藏窗口安排一帧，页面没有调用 `run()` 也能完成。
下载由 GPU fence 保护，再由帧泵收取，因此编码器读帧时窗口仍能继续动画。没有截图或
取帧请求时不会分配离屏目标，正常呈现路径保持不变。隐藏窗口没有第一次交换链呈现，
所以现在会在首帧合成完成后发出 `ready`。

## 诊断

为了让 HTML/CSS/绘制流水线在没有 GPU 的情况下也可测试，窗口句柄暴露只读钩子：

```ts
win.computedStyle(selector, property)  // e.g. ("#main", "width") -> "60%"
win.queryCount(selector)               // 匹配元素的数量
win.getBoundingClientRect(selector)    // { x, y, width, height }（边框盒，含变换）
win.documentTree()                     // 序列化的 DOM（调试用）
win.layoutTree()                       // 序列化的布局盒（调试用）
win.paintCount()                       // 显示列表中填充矩形的数量
win.paintList()                        // 序列化的显示列表（调试用）
win.inlineSvg(selector)                // 序列化的内联 <svg>：{ markup, width, height, shapes }
win.measureText(text, fontSize?, family?)  // 整形后的推进宽度（像素）
win.fontMetrics(fontSize?, family?)    // { ascent, descent, lineHeight, ready }
win.hitTest(x, y)                      // 最深的元素描述符，或 ""
win.sendEvent(type, options?)          // 合成输入（测试用）；也支持
                                       // "textInput" + { text } 与
                                       // "composition*" 事件 + { data }
win.advance(ms)                        // 推进 CSS transition 时钟（测试用）
win.stats()                            // 引擎/运行时计数器（内存排查用）
```

`win.inlineSvg(selector)` 返回引擎为第一个匹配 `selector` 的 `<svg>` 元素构建的
独立 SVG 文档（`markup`），以及 NanoSVG 从它解析出的固有尺寸与图形数量；没有
匹配或元素不是 `<svg>` 时返回 `undefined`。它让序列化器的规范大小写
（`viewBox`、`linearGradient`、`gradientUnits` 等）无需 GPU 即可测试——HTML
解析器会把它们全部小写化。

`win.stats()` 返回 `{ heapBytes, heapAllocations, treeNodes, detachedRoots,`
`detachedNodes, handles, handleSlots, listeners }`：运行时存活堆、DOM 树规模、
分离节点池（detached pool）以及元素句柄表。稳定状态下它们都应保持常量——若
`detachedNodes` 或 `handles` 持续上升，说明程序移除节点的速度快于释放速度
（见[节点生命周期](./dom.md)）。

同一个对象还报告上一帧做了什么以及程序累计做了多少工作，渲染开销就是靠它度量
（见[性能](./rendering.md#性能m20)）：

| 字段 | 含义 |
| --- | --- |
| `frameMs`、`scriptMs`、`restyleMs`、`layoutMs`、`paintMs`、`uploadMs`、`drawMs` | 上一帧各阶段耗时（毫秒）。`scriptMs` 是 `requestAnimationFrame` 回调内部的时间——页面自身的 AOT 代码加上它执行的 WebGL 命令录制——因此 `frameMs - scriptMs - restyleMs - paintMs - uploadMs - drawMs` 是循环自身的开销 |
| `webglDrawMs`、`webglUniformMs` | WebGL 绘制录制与 uniform 上传耗时（都属于 `scriptMs`；仅在设置 `XT_GUI_PERF` 时记录） |
| `frames`、`presents`、`exposes`、`deferred`、`skippedFrames`、`starvedFrames`、`transitionFrames` | 帧循环活动：`presents` 是提交呈现的帧数，`exposes` 是窗口系统用 expose/shown/restore 事件要求的呈现帧数，`deferred` 是取不到可绘制目标而被推迟的呈现帧数，`skippedFrames` 是无需提交的帧数，`starvedFrames` 是要求呈现却拿不到可绘制目标的帧数 |
| `restyles`、`restyleNodes`、`rulesEvaluated`、`mediaEvaluated`、`layouts`、`layoutBoxes` | 层叠与布局的工作量 |
| `textShapeCalls`、`textShapeHits`、`textCacheBytes`、`textCacheEntries` | 整形缓存的未命中/命中与占用 |
| `paints`、`paintOps`、`drawRuns`、`drawCalls`、`uploadSubmits`、`vertices`、`syncNodes` | 显示列表、绘制调用与上传的工作量 |
| `canvasDraws`、`canvasUploads`、`canvasUploadBytes` | Canvas 2D 绘制次数、纹理上传次数与拷贝字节数（局部重绘只上传脏矩形） |
| `webglDraws`、`webglPasses`、`webglPipelineMisses`、`webglBufferUploadBytes` | WebGL 绘制次数、打开的渲染 pass 数、新建管线数与缓冲拷贝字节数 |
| `webglSetupMisses`、`webglSamplerBinds`、`webglStateBinds` | 预构建绘制缓存的未命中数、sampler 集合绑定次数与动态状态绑定次数；稳定场景只会在没见过的布局上未命中，并且只在纹理/uniform 集合真正变化时重绑 sampler |

除 `*Ms` 时间外，所有字段都是累计值，因此两次快照相减即得到一帧的工作量。
`restyleMs` 覆盖层叠**以及**它触发的布局过程（布局过程本身也单独报告为
`layoutMs`）。`presents - exposes - deferred` 才是仅由页面要求的呈现帧数：
expose/shown/restore 事件表示窗口内容已丢失、必须重绘，而具体时机由窗口服务器
决定；deferred 呈现则是重放某一帧在取不到交换链图像时已经构建好的内容，
`starvedFrames` 统计这些帧（该值持续增长说明窗口完全没有被更新）。
`XT_GUI_PERF=1` 会把同样的数字打印到 stderr（逐帧一行；`XT_GUI_PERF=<N>` 则每
N 帧取平均），其中也包含页面自身工作的 `script=`、`gldraw=` 与 `gluni=`。

两个环境变量决定程序的驱动方式。`XT_GUI_URL` 提供页面的初始 `location`：可以是
裸 `?query`、`#hash`，或 `path?query#hash`（origin 始终是
`xbintsc://localhost`）。编译后的程序没有地址栏，这是浏览器版本的
`?bench=1`、`?q=low`、`#shot` 等入口在原生版仍然可达的方式。`XT_GUI_FRAME_MS`
覆盖 `run()` 的帧周期：未设置时跟随显示器刷新率，正数固定周期，`0` 恢复历史上
不节流的循环（供基准与测试保留旧时序）。

它们被 `tests/e2e/gui-*.test.ts` 用来断言解析、选择器匹配、特异性、继承、
`!important` 与布局几何。它们在之后仍可用于调试。

## 多窗口

多窗口由对象模型自然得出：`createWindow` 返回一个原生对象句柄；每个句柄
拥有自己的 `SDL_Window`/GPU 表面与自己的 DOM 树。`run()` 驱动一个共享主循环，
它每帧 tick 所有窗口，并在最后一个窗口关闭时退出。
