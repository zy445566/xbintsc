# GUI API

> Part of the [GUI extension](../gui.md); the engine overview, locked
> decisions and roadmap live there.

## TS-facing API

```ts
import { createWindow, run, quit } from "gui";

const win = createWindow({ title: "Demo", width: 900, height: 600 });
win.setBackground("#14161c");
win.loadHTML(INDEX_HTML);              // parses HTML/CSS and computes styles
win.on("ready", () => console.log("first frame presented"));
win.on("close", () => console.log("window closed"));

run();                                 // drives the main loop until all windows close
```

Methods implemented on a window handle: `setTitle` / `setSize` / `loadHTML` /
`getHTML` / `setBackground` / `close` / `isOpen` / `on` / `off`, plus `driver()`,
which reports the SDL_GPU backend in use (`"vulkan"`, `"direct3d12"`, `"metal"`,
… — SDL picks the best one the device supports), plus `capture` / `capturePixels` /
`captureFrames` (see [Window capture](#window-capture)). The Web spellings are available
too: `addEventListener` / `removeEventListener` take the standard options bag
(`capture`, `once`, `passive`, `signal`), and `closed` mirrors `isOpen()`, so a
document written against the browser API runs unchanged.

Element listeners accept the same options: `{ once }` drops the listener after
its first call, `{ passive: true }` makes `preventDefault()` a no-op, and
`{ signal }` (an `AbortSignal` from `new AbortController()`) removes it on
abort, including a signal that was already aborted when the listener was added.
`element.dispatchEvent(event)` dispatches the *same* event object (identity is
observable), fills in `target` / `currentTarget` / `eventPhase` and records the
path for `event.composedPath()`. `new Event(...)`, `new CustomEvent(...)`,
`new MouseEvent(...)`, `new KeyboardEvent(...)`, `new PointerEvent(...)`,
`new WheelEvent(...)`, `new FocusEvent(...)`, `new InputEvent(...)` and
`new SubmitEvent(...)` keep every field of their `init` object (`detail`,
`composed`, the mouse/keyboard members, …). Window listeners take the same bag
(capture is part of listener identity; window delivery has no capture phase).

Window navigation is real: `scrollTo(x, y)` / `scrollTo({ left, top })` /
`scrollBy(...)` move the page viewport (clamped to the content bounds; painting
and hit testing follow it), and `scrollX` / `scrollY` / `pageXOffset` /
`pageYOffset` report it. `focus()` raises the OS window and sets
`document.hasFocus()`; `blur()` clears it. Events emitted:
`ready` (after the first presented frame), `load`, `close`, `resize`, `scroll`,
`focus`, `blur` and the input events `mousemove`, `mousedown`, `mouseup`,
`click`, `wheel`, `keydown`, `keyup`, `keypress`, `textInput`,
`compositionstart` / `compositionupdate` / `compositionend`, `beforeinput`,
`input`, `change`, `submit` and `reset`.

Pointer Lock is implemented through SDL's relative mouse mode:
`element.requestPointerLock()` returns a promise that resolves once the lock is
active (and `pointerlockchange` has fired), `document.pointerLockElement` is the
locked element, `document.exitPointerLock()` releases it, and a request the host
cannot honour rejects and fires `pointerlockerror`. `Escape` and losing window
focus release the lock.

Exceptions thrown by code the engine invokes (an element or window listener, a
timer, an animation frame, a media event) are page errors, not process
termination: the engine catches them at its callback boundary and mirrors the
browser surfaces. `window.onerror` receives
`(message, source, line, column, error)`, `addEventListener("error", …)`
receives an `ErrorEvent`-like object (`.message`, `.error`, `.filename`,
`.lineno`, `.colno`) and a rejection nobody observes becomes an
`unhandledrejection` event (also available as
`window.onunhandledrejection` with `.reason` / `.promise`). The default log line
goes to stderr; return `true` from `onerror` or call `event.preventDefault()` to
suppress it. Handlers that throw are reported and do not close the window.

Programmatic `setSize` settles the request and fires `resize` synchronously
(once) when the size actually changes, so a page that never pumps SDL events
still sees the event; a later backend event for the same size is ignored.
`createWindow(options)` honours more than the title and size:
`{ title, width, height, highDensity, resizable, borderless, alwaysOnTop,
hidden, fullscreen, x, y, opacity, maximized, minimized, headless, pixelRatio }`
map to the matching SDL window flags/calls or select a headless page instead
of creating one.

## Headless pages

`createWindow({ headless: true, width, height, pixelRatio })` returns the normal
window handle but creates no native window, GPU surface or swapchain. It does
not need a desktop session or virtual display. SDL_GPU requires SDL's video
subsystem to select a backend even when no window is wanted: the engine uses the
normal video driver when one initializes, and otherwise falls back to SDL's
windowless offscreen or dummy driver. The page still renders through an
offscreen GPU target, so a usable Metal/Vulkan/D3D12 device is required; no
software fallback is implied. A GPU failure still exits with status 77 for the
autotools skip convention.

This is different from a hidden window: `hidden: true` creates a native window
that is not shown, while `headless: true` has no native window to show.
Combining the two is rejected, as are window appearance options such as
`borderless`, `fullscreen`, `x`, `opacity` or `minimized`; `highDensity` is
ignored in headless mode. `width` and `height` are the CSS viewport and
`pixelRatio` (default 1, valid range `(0, 16]`) is its fixed output scale.
`devicePixelRatio`, screenshots and frame dimensions use that value. There is
no per-display density to follow.

Page methods (`loadHTML`, `setSize`, `document`, events, `sendEvent`,
`capture`, `capturePixels`, `captureFrames`, `close`) work on the same handle.
`setSize` resizes the viewport immediately because there is no window manager
to negotiate with. Page focus and blur can still change `document.hasFocus()`,
but they never raise an OS window. Native dialogs, pointer lock and operations
that need a window have no native effect. Create the headless window before
page code reads the bare global `window`: an implicit window is always a native
one, and a later `headless: true` cannot turn it into a headless page.

`window.confirm(message)` / `window.prompt(message, defaultValue)` never drop
their arguments: with `XT_GUI_DIALOGS=1` and a live window they show a native
message box; otherwise the message goes to stderr and the documented default is
returned (`confirm` → `false`, `prompt` → `defaultValue` or `""`).

On Windows a GUI program is linked as a **Windows-subsystem** executable, so
launching it does not flash a console window. That also means stdout/stderr go
nowhere when it is started from Explorer; set `app.console: true` in
`xbintsc.config.json` to keep the console subsystem (useful while debugging).

A host without a usable GPU cannot run a displayed, hidden or headless page.
When SDL cannot open a video driver for a native window or create a
Metal/Vulkan/D3D12 device, the engine prints the reason and exits with status
**77** — the autotools "skip" convention, so CI and scripts can tell "this
machine has no GUI" from "the program failed". A window that cannot be opened
after that (an SDL window or GPU-claim error) makes
`createWindow` throw a JavaScript `Error`; it no longer returns an `undefined`
handle that fails a line later as `Cannot read properties of undefined`.

If a headless process had to use an offscreen or dummy video driver, it cannot
create a native window later in that process; create any native window first
when a program needs both. On a host with a normal display driver the driver
stays available, so that restriction does not apply.

## Browser globals

A document ported from the web rarely stops at `createWindow`. With `--ext gui`
the runtime also serves the small browser surface such ports touch, without the
program declaring any of it:

```ts
const ctx = new AudioContext();            // also window.AudioContext
ctx.createGain().connect(ctx.destination);
document.querySelector("#start").addEventListener("click", () => {});
console.log(navigator.userAgent, window.innerWidth, location.href);
requestAnimationFrame(frame);
```

| Global | Value |
| --- | --- |
| `window`, `self` | the most recently opened window handle (one is opened implicitly if the program has not created one yet), so `window.innerWidth`, `window.addEventListener`, `window.setTimeout`, `window.localStorage`, `window.location`, `window.devicePixelRatio` and `window.matchMedia` all work |
| `document` | that window's document handle |
| bare window members | a browser's global scope *is* the window, so `innerWidth`, `innerHeight`, `outerWidth`, `outerHeight`, `devicePixelRatio`, `location`, `screen`, `scrollX`/`scrollY`, `addEventListener`/`removeEventListener`/`dispatchEvent`, `setTimeout`/`clearTimeout`/`setInterval`/`clearInterval`, `queueMicrotask`, `focus`/`blur`, `scrollTo`/`scrollBy` resolve without the `window.` prefix. Each is a live member read of the window (`xt_get(window, name)`; a call goes through `xt_call_method`), so `innerWidth` tracks resizes and `location.href` stays the real object. `screen` describes the display (`width`/`height`/`availWidth`/`availHeight`/`colorDepth`/`pixelDepth`/`orientation`), not the window |
| `navigator` | `userAgent` (a desktop Chrome string ending in `xbintsc`), `platform`, `vendor`, `language(s)`, `hardwareConcurrency`, `maxTouchPoints`, `onLine`, `vibrate()` |
| `localStorage` | an in-memory `getItem` / `setItem` / `removeItem` / `clear` / `key` / `length` store |
| `AudioContext`, `webkitAudioContext` | a Web Audio graph with a real mixer and decoder (see below) |
| `fetch(input, init)` | the core runtime's HTTP/1.1 client, available to GUI programs too: `http://` and `https://` (the latter links the optional `tls` feature), plus local `file://` and relative paths; responses are buffered. See [Implemented fetch](../implemented/fetch.md). |
| `Event`, `CustomEvent`, `ProgressEvent`, `MouseEvent`, `KeyboardEvent`, `PointerEvent`, `WheelEvent`, `FocusEvent`, `InputEvent`, `SubmitEvent` | event constructors; the `init` argument is kept as given (`detail`, `composed`, mouse/keyboard fields, …) |
| `AbortController`, `AbortSignal` | a real controller/signal pair for `{ signal }` listener removal, with `abort()`, `aborted`, `reason`, `onabort` and `throwIfAborted()` |
| `MutationObserver` | a real constructor whose observers are **inert**: `observe(target, options)`, `disconnect()` and `takeRecords()` (always `[]`) exist, but no record is ever queued and the callback never fires. Bundlers install one unconditionally — Vite's `modulepreload` polyfill calls `new MutationObserver(…).observe(document, …)` before the page runs — so the name and the methods have to exist or the whole script aborts with a `TypeError` (see [Known issues](./known-issues.md)) |
| `HTMLCanvasElement`, `HTMLImageElement`, `WebGLRenderingContext`, `WebGL2RenderingContext`, `WebGLBuffer`/`WebGLTexture`/`WebGLShader`/`WebGLProgram`/`WebGLFramebuffer`/`WebGLRenderbuffer`/`WebGLUniformLocation`/`WebGLActiveInfo`/`WebGLVertexArrayObject`/`WebGLSampler`/`WebGLQuery`/`WebGLSync`/`WebGLTransformFeedback` | real constructor values. `canvas.getContext("webgl")` and `getContext("webgl2")` return GPU contexts (see [WebGL](./webgl.md)). |
| `ImageBitmap`, `createImageBitmap(source)` | immutable bitmaps backed by decoded pixels (`<img>`, `<canvas>`, `<video>` frames, `OffscreenCanvas` and `ImageData` shapes); the promise resolves immediately and `texImage2D` accepts the result |
| `OffscreenCanvas` | a real 2D offscreen bitmap with `getContext("2d")`, `width`/`height`, `transferToImageBitmap()` and `convertToBlob()`; `canvas.transferControlToOffscreen()` hands an element's bitmap over (see [Canvas](./canvas.md)). There is no offscreen WebGL context. |
| `ImageData`, `XRWebGL*`, `Request`, `Headers`, `Response`, `DOMParser` | `typeof` probes answer `"undefined"` (no XR, DOM parser or streaming backend), which lets a page take its "unsupported" branch instead of calling a no-op stub. `fetch` still works and resolves with a response-shaped object, but there is no `Response` constructor and `response.arrayBuffer()` currently returns a byte array rather than an `ArrayBuffer`; `ReadableStream` and the other Web Streams classes come from the core runtime. Three.js pages use its real renderer on this backend (see [Known issues](./known-issues.md)). |
| `VideoFrame`, `OfflineAudioContext`, `Float16Array` | what a media/three.js feature probe expects. `VideoFrame` is a real constructor value, so `frame instanceof VideoFrame` is a safe `false` instead of a `TypeError`; `OfflineAudioContext` constructs an object but has no offline renderer behind it (a page that renders audio offline still needs `AudioContext`); `Float16Array` is `undefined`, so `typeof Float16Array < "u"` takes the fallback path (there is no 16-bit float element type). |
| `requestAnimationFrame` / `cancelAnimationFrame` | queued on the window's frame list; see [Runtime integration](./runtime.md) |
| `alert` / `confirm` / `prompt`, `matchMedia`, `getComputedStyle`, `escape` | host implementations. `matchMedia` returns a **live** list (cached per query): `matches` is re-evaluated on resize and `change` listeners fire when it flips. `confirm`/`prompt` use a native dialog only with `XT_GUI_DIALOGS=1`; otherwise they report the message on stderr and return the documented default (Annex B `escape` encodes per UTF-16 code unit, matching `decodeURIComponent(escape(bytes))`) |

`getElementById` / `querySelector` are answered even before `loadHTML` runs: the
handle is *pending* and binds to the real node the first time it is used, so a
module that caches `document.querySelector("#id")` at import time keeps working.
Once the page is parsed a miss answers `undefined`, like the browser.

### Web Audio

`new AudioContext()` builds a real graph and mixes it: `runtime/ext_gui/audio_mixer.cpp`
renders 48 kHz stereo float in 128-frame quanta, multiple inputs are summed at
every node, and the first `start()`/`resume()` opens the default SDL playback
device (best effort — a headless host keeps rendering silently). The graph is
rendered on the SDL audio thread from native state; the page never has to pump
it, and no runtime value is touched off the main thread.

Implemented nodes: `createGain`, `createOscillator` (sine, square, sawtooth,
triangle), `createBufferSource` (buffer, loop, loopStart/loopEnd,
playbackRate/detune), `createBiquadFilter` (lowpass, highpass, bandpass,
lowshelf, highshelf, peaking, notch, allpass), `createDynamicsCompressor`,
`createStereoPanner`, `createConstantSource`, `createDelay(maxDelayTime)`,
`createWaveShaper` (`curve`, `oversample`), `createConvolver` (`buffer`,
`normalize`), `createAnalyser` (`fftSize`, `frequencyBinCount`,
`smoothingTimeConstant`, `minDecibels`/`maxDecibels` and the four
`get…Data` methods), `createPanner` (`positionX/Y/Z` and `orientationX/Y/Z` as
AudioParams, the distance/cone properties, `setPosition`/`setOrientation`),
`createMediaElementSource` and `createMediaStreamSource`, plus
`context.listener` with its nine AudioParams.
`connect` returns the destination so chains chain (`src.connect(gain).connect(ctx.destination)`),
`disconnect()` / `disconnect(target)` update the native graph, and `start(when, offset, duration)` /
`stop(when)` are honoured on the graph's clock. Nodes outside this list
(`createChannelSplitter`, `createChannelMerger`, `createPeriodicWave`,
`createIIRFilter`, `createScriptProcessor`, …) are not provided, so their
methods are simply absent.

The convolver is a **partitioned FFT** convolution (128-frame partitions, 256-point
transforms) so a reverb impulse response of a second or two stays affordable;
`normalize` (the default) scales the response so a white-noise input keeps its
level. A 1.4 s response costs about 10 % of realtime, a 2.2 s one about 18 %.
The analyser applies the spec's Blackman window and decibel mapping, and keeps
`smoothingTimeConstant` as a moving average across calls. The panner uses
equal-power panning against `context.listener` plus the linear/inverse/exponential
distance models and the cone attenuation; `panningModel = "HRTF"` is accepted but
runs the same equal-power path (no HRIR data set is shipped). The two media
sources are valid nodes with no signal — the engine has no media-capture or
element-audio pipeline, so they are silent rather than absent.

Graph mutations (`connect`, `start`/`stop`, the effect setup calls) and every
`AudioParam` schedule are **queued** instead of taking the mixer's render lock.
The page appends a command to a FIFO and the audio thread applies the batch at
the next quantum boundary, with the mutex already held. A convolver send makes a
single 128-frame quantum take a few milliseconds, so taking that lock from the
page made a per-frame `gain.value = …` wait for the current quantum — on a
scene that schedules sound every frame that was the largest main-thread audio
cost. Ordering is preserved (one FIFO for parameter updates and graph changes);
`AudioContext.currentTime` is an atomic read, and `AudioParam.value` drains the
queue first so a getter observes a just-written value. A node the audio thread
has not inserted yet is a special case: writes to it are applied directly to the
pending node (which `AudioParam.value` reads), because on a host with no audio
device — a headless runner, or any program that builds its graph before the
first `start()` — nothing would ever drain the FIFO.

Two environment variables separate the audio costs while profiling:
`XT_GUI_AUDIO_SILENT=1` renders silence but keeps the clock and the locking
(isolates the mixer's DSP cost from the page's Web Audio calls), and
`XT_AUDIO_PROFILE=1` prints the audio thread's wall time, lock wait, render duty
and worst quantum at shutdown (`xt_audio: …` on stderr).

Every `AudioParam` has a live `value` plus `setValueAtTime` /
`linearRampToValueAtTime` / `exponentialRampToValueAtTime` / `setTargetAtTime` /
`cancelScheduledValues` / `cancelAndHoldAtTime`. The automation timeline is
evaluated per sample, so a ramp keeps moving while the page is idle.
`currentTime` advances with the rendered quanta.

`createBuffer(channels, length, sampleRate)` returns an AudioBuffer whose
`getChannelData(i)` is a real `Float32Array`, so samples can be generated
procedurally. `decodeAudioData(bytes)` returns a promise for a decoded
AudioBuffer: WAV (PCM 8/16/24/32-bit, IEEE float 32/64, A-law and µ-law) is
decoded by the engine itself; MP3, AAC/M4A, Vorbis, Opus and FLAC need the
optional `media` link feature (auto-selected when the program calls
`decodeAudioData`), whose FFmpeg decoder is used as
the fallback. `bytes` may be an ArrayBuffer, a typed array, a Node `Buffer`, or
the raw byte string `fs.readFileSync` returns (this runtime has no dedicated
binary type, and that string's storage is exactly the file bytes). The result
is resampled to the context's 48 kHz, so `buffer.sampleRate` matches
`context.sampleRate`; the promise rejects with an `EncodingError` when nothing
can decode the bytes.

`resume()` / `suspend()` / `close()` control the device and the `state`
property; `sampleRate` is 48000, like the media decoder.

For tests and diagnostics an **offline** context renders synchronously:

```ts
const ctx = new AudioContext({ __offline: true });
// … build the graph and start sources …
const samples = ctx.__render(480);   // interleaved stereo Float32Array
```

This private hook never opens a device and is not part of the Web Audio API; it
is what `tests/e2e/gui-audio.test.ts` uses to pin the mixer math.

Input handlers receive a single payload object (lifecycle handlers receive none):

```ts
win.on("click", (e) => console.log(e.x, e.y, e.button, e.target));
win.on("wheel", (e) => console.log(e.deltaX, e.deltaY));
win.on("keydown", (e) => console.log(e.key, e.code, e.ctrlKey, e.shiftKey));
```

`document.addEventListener("keydown", handler)` receives the same event after it
bubbles from the focused element or `<body>`, before the window listeners run.
`code` is the physical key and uses the browser spelling (`"KeyW"`,
`"ArrowUp"`, `"Space"`); `key` is the produced value (`"w"`/`"W"`, `"ArrowUp"`,
`" "`). See [input.md](./input.md).

| Field | Events | Meaning |
| --- | --- | --- |
| `x`, `y` / `clientX`, `clientY` | pointer, wheel | viewport-relative logical pixels |
| `movementX`, `movementY` | pointer | raw motion since the previous event (pointer-lock aiming); `0` on button events |
| `button` | pointer | `0` left, `1` middle, `2` right (`-1` for move) |
| `clicks` | pointer | click count reported by the OS |
| `deltaX`, `deltaY` | wheel | scroll amount (`deltaY` positive = down) |
| `key`, `code` | keyboard | browser `KeyboardEvent` spellings: produced value and physical key |
| `repeat`, `ctrl`, `shift`, `alt`, `meta` | keyboard | modifiers (the legacy DOM spellings) |
| `ctrlKey`, `shiftKey`, `altKey`, `metaKey` | keyboard | modifiers (the current DOM spellings) |
| `data` | composition | pre-edit text (`compositionstart`/`update`/`end`) |
| `text` | `textInput` | the text an IME/keyboard layout produced |
| `target` | pointer, wheel | deepest element under the point as a CSS-like descriptor (`div#main.card`), or absent |

## Window capture

A window handle can return its current page as pixels without making the window
visible or bringing it to the foreground:

```ts
const png = await win.capture();             // PNG file bytes as ArrayBuffer
const shot = await win.capturePixels();      // { width, height, format, data }
const stream = win.captureFrames({ fps: 30 });
const reader = stream.getReader();
const { value: frame } = await reader.read();
await reader.cancel();
```

- `capture()` resolves to an `ArrayBuffer` containing a PNG. `capturePixels()` resolves to
  `{ width, height, format: "rgba8", data: ArrayBuffer }`. Both resolve for the first
  complete frame rendered after the call: DOM changes made before the call are included,
  and a call from an animation callback is served after that callback rather than
  re-entering the renderer. A hidden, minimized or occluded window uses the same path;
  taking a picture never shows, raises or focuses it.
- Sizes are physical pixels of the page viewport. Capture returns the RGBA8 image the
  window would display, with no system title bar, border, pointer or audio. The pixels
  are row-major from the top-left with no row padding, sRGB-encoded, with straight
  (non-premultiplied) alpha. PNG output uses exactly these pixels. The engine can
  normalise the 8-bit RGBA/BGRA window targets it uses on the supported GPU backends;
  a backend without such a readable target rejects the request explicitly.
- Each result owns its `ArrayBuffer`; later frames, buffer reuse and closing the window
  cannot change bytes already returned. Concurrent requests each receive their own copy.
  A closed window, unavailable GPU or failed render rejects the promise instead of
  returning a stale or empty frame.
- `captureFrames({ fps })` returns a pull-driven `ReadableStream`, not a `MediaStream`.
  Each value is a raw `rgba8` frame with the same fields as `capturePixels()` plus
  `timestamp` (milliseconds on the same clock as `requestAnimationFrame`) and a
  per-stream, incrementing `sequence`. `fps` defaults to 30 and is the minimum interval
  between frames, not a promised rate. A `read()` asks for one frame, so a slow consumer
  skips time instead of accumulating a queue. `reader.cancel()` stops capture without
  closing the window; window closing errors a live stream. This is a source for a video
  encoder or pipe, not an encoded video format.

Capture is part of the GUI compositor, so text, CSS, images, Canvas 2D, WebGL and video
frames have the same contents as on screen. The request schedules a frame for a static
or hidden window, including pages that never call `run()`. The download runs behind a
GPU fence and is collected by the frame pump, so an encoder can read frames while the
window continues to animate. Without capture or stream requests no offscreen target is
allocated and the normal presentation path is unchanged. A hidden window now emits
`ready` after its first composed frame, because it has no first swapchain presentation.

## Diagnostics

So the HTML/CSS/paint pipeline is testable without a GPU, a window handle
exposes read-only hooks:

```ts
win.computedStyle(selector, property)  // e.g. ("#main", "width") -> "60%"
win.queryCount(selector)               // number of matching elements
win.getBoundingClientRect(selector)    // { x, y, width, height } (border box, transformed)
win.documentTree()                     // serialized DOM (debugging)
win.layoutTree()                       // serialized layout boxes (debugging)
win.paintCount()                       // number of filled rectangles in the display list
win.paintList()                        // serialized display list (debugging)
win.inlineSvg(selector)                // serialized inline <svg>: { markup, width, height, shapes }
win.measureText(text, fontSize?, family?)  // shaped advance width in pixels
win.fontMetrics(fontSize?, family?)    // { ascent, descent, lineHeight, ready }
win.hitTest(x, y)                      // deepest element descriptor, or ""
win.sendEvent(type, options?)          // synthesise input (testing); also
                                       // "textInput" + { text } and the
                                       // "composition*" events + { data }
win.advance(ms)                        // step the CSS transition clock (testing)
win.stats()                            // engine/runtime counters (memory debugging)
```

`win.inlineSvg(selector)` returns the standalone SVG document the engine builds
from the first `<svg>` element matching `selector` (`markup`), together with the
intrinsic size and shape count NanoSVG parses out of it; it is `undefined` when
nothing matches or the element is not an `<svg>`. It makes the serializer's
canonical casing (`viewBox`, `linearGradient`, `gradientUnits`, …) testable
without a GPU — the HTML parser delivers those names lowercased.

`win.stats()` returns `{ heapBytes, heapAllocations, treeNodes, detachedRoots,`
`detachedNodes, handles, handleSlots, listeners }`: the live runtime heap, the
size of the DOM tree, the detached-node pool, and the element-handle tables. In a
steady state every one of them is constant — a climbing `detachedNodes` or
`handles` means the program removes nodes faster than it releases them (see
[Node lifetime](./dom.md#node-lifetime)).

The same object reports what the last completed frame did and how much work the
program has done in total, which is how rendering cost is measured (see
[Performance](./rendering.md#performance-m20)):

| Field | Meaning |
| --- | --- |
| `frameMs`, `scriptMs`, `restyleMs`, `layoutMs`, `paintMs`, `uploadMs`, `drawMs` | phase timings of the last frame (milliseconds). `scriptMs` is the time inside `requestAnimationFrame` callbacks — the page's own AOT code plus the WebGL command recording it does — so `frameMs - scriptMs - restyleMs - paintMs - uploadMs - drawMs` is the loop's own overhead |
| `webglDrawMs`, `webglUniformMs` | WebGL draw recording and uniform uploads (both are part of `scriptMs`; recorded only while `XT_GUI_PERF` is set) |
| `frames`, `presents`, `exposes`, `deferred`, `skippedFrames`, `starvedFrames`, `transitionFrames` | frame loop activity: `presents` counts swapchain frames, `exposes` the presents the window system asked for with an expose/shown/restore event, `deferred` the presents a starved frame postponed, `skippedFrames` the frames nothing needed and `starvedFrames` the frames that asked to present and got no drawable target |
| `restyles`, `restyleNodes`, `rulesEvaluated`, `mediaEvaluated`, `layouts`, `layoutBoxes` | cascade and layout work |
| `textShapeCalls`, `textShapeHits`, `textCacheBytes`, `textCacheEntries` | shaping cache misses/hits and its occupancy |
| `paints`, `paintOps`, `drawRuns`, `drawCalls`, `uploadSubmits`, `vertices`, `syncNodes` | display-list, draw-call and upload work |
| `canvasDraws`, `canvasUploads`, `canvasUploadBytes` | Canvas 2D draw calls, texture uploads and the bytes copied (a partial redraw uploads only its dirty rectangle) |
| `webglDraws`, `webglPasses`, `webglPipelineMisses`, `webglBufferUploadBytes` | WebGL draw calls, render passes opened, pipelines created and buffer bytes copied |
| `webglSetupMisses`, `webglSamplerBinds`, `webglStateBinds` | prepared-draw cache misses, sampler-set binds and dynamic-state binds; a steady scene misses only on layouts it has not seen and binds samplers when the texture/uniform set actually changes |

Every field except the `*Ms` timings is cumulative, so subtract two snapshots to
get one frame. `restyleMs` covers the cascade **and** the layout pass it
triggers (which is also reported on its own as `layoutMs`).
`presents - exposes - deferred` counts the presents only the page asked for: an
expose/shown/restore event means the window has no contents and must be redrawn,
at a time the window server chooses, and a deferred present replays work an
earlier frame built when no swapchain image was available (`starvedFrames` counts
those frames — a climbing value means the window is not being updated at all).
`XT_GUI_PERF=1` prints the same numbers on stderr (one line per frame;
`XT_GUI_PERF=<N>` averages over N frames), including `script=`, `gldraw=` and
`gluni=` for the page's own work.

Two environment variables shape how a program is driven. `XT_GUI_URL` supplies
the page's initial `location`: a bare `?query`, a `#hash`, or
`path?query#hash` (the origin stays `xbintsc://localhost`). A compiled program
has no address bar, so this is how a browser build's `?bench=1`, `?q=low` or
`#shot` entry points stay reachable. `XT_GUI_FRAME_MS` overrides the `run()`
frame period: unset follows the display refresh rate, a positive value fixes the
period and `0` restores the historical uncapped loop (for benchmarks and tests
that want the old timing).

They are used by `tests/e2e/gui-*.test.ts` to assert parsing, selector matching,
specificity, inheritance, `!important` and layout geometry. They will stay useful
afterwards for debugging.

## Multiple windows

Multiple windows fall out of the object model: `createWindow` returns a native
object handle; each handle owns its own `SDL_Window`/GPU surface and its own DOM
tree. `run()` drives one shared main loop that ticks every window and exits when
the last one closes.
