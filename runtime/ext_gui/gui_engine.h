/*
 * xbintsc GUI engine — internal header.
 *
 * The engine owns one SDL3 window + SDL_GPU device per `createWindow(...)`
 * call. Windows are exposed to TypeScript as runtime objects whose methods live
 * on a shared prototype (see `window.cpp`). The three `xt_gui_*` entry points
 * below use the uniform `(argc, argv)` ABI the extension bindings expect.
 *
 * SDL3 and its dependencies are linked into `gui.a`; only the SDL3 headers
 * (`SDL3/SDL.h`) are needed to build these translation units.
 */
#ifndef XT_GUI_ENGINE_H
#define XT_GUI_ENGINE_H

#include "rt.h"

#ifdef __cplusplus
extern "C" {
#endif

/* Uniform `(argc, argv)` entry points bound by `src/extensions/gui`. */
xt_value xt_gui_create_window(int32_t argc, xt_value *argv);
xt_value xt_gui_run(int32_t argc, xt_value *argv);
xt_value xt_gui_quit(int32_t argc, xt_value *argv);
double xt_gui_run_frame_period_ms(void);
void xt_gui_wait_for_frame(uint64_t deadline_ns);
/** `__registerScript(id, fn)`: record an AOT-compiled `<script>` body. */
xt_value xt_register_script(int32_t argc, xt_value *argv);
/** `__xt_defer(id, init)`: evaluate a deferred module once and cache its exports. */
xt_value xt_gui_defer_module(int32_t argc, xt_value *argv);
/** Which SDL_GPU backend the device is using (`"vulkan"`, `"direct3d12"`,
 * `"metal"`, …), or `""` before the device exists. */
const char *xt_gui_driver(void);

/** The window handle the browser globals (`window`, `document`) refer to: the
 * most recent live one, opened on demand. `createWindow` adopts that implicit
 * window instead of opening a second one. */
xt_value xt_gui_ensure_window(void);

/* The browser globals a page reaches by bare name. Code generation lowers each
 * identifier (or bare call) to one of these; nothing is declared in the source.
 * See `src/extensions/gui/index.ts` (`globalValues` / `builtins`) and
 * `runtime/ext_gui/browser.cpp`. */
xt_value xt_browser_window(int32_t argc, xt_value *argv);
xt_value xt_browser_document(int32_t argc, xt_value *argv);
xt_value xt_browser_navigator(int32_t argc, xt_value *argv);
xt_value xt_browser_local_storage(int32_t argc, xt_value *argv);
/** A global the host deliberately does not provide: `undefined`. */
xt_value xt_browser_missing(int32_t argc, xt_value *argv);
/** A DOM type name (`Image`, `HTMLCanvasElement`, …) as a constructor value. */
xt_value xt_browser_type(int32_t argc, xt_value *argv);
/** `createImageBitmap(source)`, exposed as a global *value*: returns the
 * closure the compiler stores for the bare identifier. */
xt_value xt_browser_create_image_bitmap(int32_t argc, xt_value *argv);
xt_value xt_browser_request_animation_frame(int32_t argc, xt_value *argv);
xt_value xt_browser_cancel_animation_frame(int32_t argc, xt_value *argv);
xt_value xt_browser_match_media(int32_t argc, xt_value *argv);
xt_value xt_browser_computed_style(int32_t argc, xt_value *argv);
xt_value xt_browser_escape(int32_t argc, xt_value *argv);
xt_value xt_browser_alert(int32_t argc, xt_value *argv);
xt_value xt_browser_prompt(int32_t argc, xt_value *argv);
/** The bare `confirm(message)` global (the window method shares the engine). */
xt_value xt_browser_confirm_global(int32_t argc, xt_value *argv);
/** Install `innerWidth`, `setTimeout`, `navigator`, … on the window prototype. */
void xt_browser_install_window(xt_value proto);
/** Poll and dispatch pending SDL input events once (the browser frame pump in
 * `browser.cpp` calls it; `run()` has its own loop). */
void xt_gui_pump_events(void);
/** Arm the frame pump for a page that drives itself from
 * `requestAnimationFrame` instead of calling `run()` (see `browser_loop.cpp`). */
void xt_browser_schedule_frame(void);
/** Whether `run()` currently owns the frame loop (the pump then stays idle). */
int xt_gui_run_active(void);

/* Page-level error reporting (error_report.cpp). `xt_gui_invoke` runs one
 * host-invoked callback under a `try` boundary so a throw reaches the window's
 * `error`/`unhandledrejection` surfaces instead of terminating the process. */
void xt_gui_install_error_handlers(void);
void xt_gui_report_uncaught(xt_value error);
int xt_gui_unhandled_rejection(xt_value reason, xt_value promise);
int xt_gui_invoke(xt_value fn, xt_value thisValue, int32_t argc, xt_value *argv);

/* Web Audio objects (`audio.cpp`).
 * `AudioContext.prototype` — also the `instanceof AudioContext` target. */
xt_value xt_gui_audio_proto(void);
/** `new AudioContext(...)`: builds a real graph (mixer in `audio_mixer.cpp`)
 * and decodes through `audio_decode.cpp` + the optional media backend. The
 * device opens on the first `start()`/`resume()`; a headless host stays silent
 * while the graph still renders. */
xt_value xt_gui_audio_create(int32_t argc, xt_value *argv);

#ifdef __cplusplus
} /* extern "C" */

#include <SDL3/SDL.h>

#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

#include "canvas.h"
#include "document.h"
#include "media.h"
#include "paint.h"
#include "renderer.h"
#include "webgl_api.h"

/** One element-level event listener registered through `addEventListener`. */
struct XtGuiNodeListener {
  std::string type;
  xt_value fn;
  bool once;
  bool capture;
  /** `{ passive: true }`: `preventDefault()` is ignored while it runs. */
  bool passive;
  /** `{ signal }`: the listener is skipped once the signal is aborted. */
  xt_value signal;
};

/** One window-level listener (`window.addEventListener`). Window delivery has
 * no capture phase, but `capture` is still part of listener identity, as in the
 * DOM; `once`, `passive` and `signal` behave like the element ones. */
struct XtGuiWindowListener {
  std::string type;
  xt_value fn;
  bool once;
  bool capture;
  bool passive;
  xt_value signal;
};

/** One pending `requestAnimationFrame` callback. */
struct XtGuiAnimationFrame {
  int id;
  xt_value fn;
};

/** One row of the window's node table: the node a handle addresses, plus the
 * generation that row was issued for. A slot is recycled after its node is
 * forgotten, and the generation is what keeps an old handle from resolving
 * through the recycled slot to an unrelated node. */
struct XtGuiNodeSlot {
  const xtgui::Node *node = nullptr;
  int generation = 0;
};

/** One media element's decoder slot. A failed open (bad `src`, or a build
 * without a decoder) is remembered so the engine does not retry it every
 * frame and fire `error` repeatedly. */
struct XtGuiMediaEntry {
  std::unique_ptr<xtgui::MediaPlayer> player;
  std::string src;
  bool failed = false;
  /** Decoder generation already handed to the image upload, so a new video
   * frame can mark the geometry dirty exactly once. */
  uint64_t rendered_generation = 0;
};

struct XtGuiCapture;

/* One live window. `object` is the JavaScript-visible handle; the record is
 * addressed from it through the hidden `__xt_gui_index` property. */
struct XtGuiWindow {
  SDL_Window *window;
  xt_value object;
  int open;
  double last_frame_ms;
  int ready;
  std::string html;
  std::unique_ptr<xtgui::XtDocument> document;
  XtGuiGeometry geometry;
  XtGuiGeometry text_geometry;
  XtGuiGeometry image_geometry;
  /** The frame's display list. Kept on the window so its payload vectors keep
   * their capacity across frames instead of being reallocated from zero on
   * every repaint. */
  xtgui::DisplayList display_list;
  float background[4];
  int width;
  int height;
  /** A headless page has no SDL window, swapchain or video subsystem. Its
   * pixels are rendered only into capture targets. */
  bool headless = false;
  /** CSS-to-output-pixel scale for a headless page. Native windows keep using
   * the window system's display density. */
  float pixel_ratio = 1.0f;
  /** Page scroll offset (CSS pixels); painting and hit testing subtract it. */
  float scroll_x = 0;
  float scroll_y = 0;
  /** `document.hasFocus()` state, toggled by `window.focus()` / `blur()`. */
  int focused = 0;
  /** Element holding the Pointer Lock (`Element.requestPointerLock`), or null
   * when the pointer is free. While set, SDL is in relative mouse mode, the
   * cursor is hidden and `mousemove` targets this element with the raw motion
   * in `movementX`/`movementY` — the shape a first-person game listens for. */
  const xtgui::Node *pointer_lock_node = nullptr;
  /** Live `matchMedia` lists for this window (one per query string). */
  std::vector<xt_value> media_lists;
  std::unordered_map<std::string, xt_value> media_lists_by_query;

  /* -- DOM object model (element handles + events) ----------------------- */
  /** `document` handle for this window (lazily created). */
  xt_value document_object = XT_UNDEFINED;
  /** Bumped on every `loadHTML`; stale handles no-op. */
  double doc_generation = 1.0;
  /** Node -> table index / cached handle, so identity is stable. */
  std::vector<XtGuiNodeSlot> node_order;
  /** Slots whose node was forgotten and which a later handle may reuse. */
  std::vector<int> free_node_slots;
  std::unordered_map<const xtgui::Node *, int> node_index;
  std::unordered_map<const xtgui::Node *, xt_value> node_handles;
  /** Element-level listeners, keyed by node. */
  std::unordered_map<const xtgui::Node *, std::vector<XtGuiNodeListener>> node_listeners;
  /** Window-level listeners registered through `window.addEventListener`. */
  std::vector<XtGuiWindowListener> window_listeners;
  /** Set by a DOM mutation; consumed by the frame loop before repainting. */
  int struct_dirty = 0;
  /** Set when something may have changed on screen (a mutation, a scroll, an
   * animation frame, a new video/canvas frame, an expose event, …). The frame
   * loop skips acquiring a swapchain and recording a render pass while it is
   * clear, so a static page does no GPU work at all; `XT_GUI_ALWAYS_PRESENT=1`
   * disables the gate. */
  int present_dirty = 1;
  /** Set when the window system asked for a redraw (map/expose/restore) since
   * the last frame. Several such events coalesce into one present, so the frame
   * loop charges at most one `exposes` counter per frame — that way
   * `presents - exposes - deferred` is the work the page caused, and a present
   * can be attributed to the compositor rather than to the document (a window
   * server delivers its first `Expose` whenever it maps the window, which no
   * test can schedule). */
  int expose_pending = 0;
  /** Set when a frame could not get a swapchain image and left its present
   * pending (see `xt_gui_render_window`). The present that finally happens
   * carries that earlier frame's work, so it is charged to `deferred`. */
  int present_deferred = 0;
  /** Set when the media/canvas tables must be reconciled with the document
   * without a restyle (a replaced document, for example): the frame loop then
   * runs the DOM walk once even though no style changed. */
  int sync_dirty = 0;
  /** Callbacks queued for the next frame, plus the id counter. */
  std::vector<XtGuiAnimationFrame> animation_frames;
  /** One decoder per `<video>`/`<audio>` element, keyed by the element node. The
   * map doubles as the set of elements whose media is loaded; `gui_media.cpp`
   * reconciles it with the live DOM every frame. */
  std::unordered_map<const xtgui::Node *, XtGuiMediaEntry> media_players;
  /** One `Canvas2D` per `<canvas>` element, keyed by the element node. Created
   * lazily by `getContext("2d")` (or by `xt_gui_canvas_sync` for a live canvas),
   * released when the node is forgotten or the document reloads. */
  std::unordered_map<const xtgui::Node *, std::unique_ptr<xtgui::Canvas2D>> canvases;
  /** Canvases whose element handle was created before `loadHTML` (a module
   * that calls `getElementById("scene").getContext("2d")` while it
   * initialises). Keyed by canvas id; moved into `canvases` when the pending
   * handle binds to the parsed element. */
  std::unordered_map<uint64_t, std::unique_ptr<xtgui::Canvas2D>> pending_canvases;
  /** `new OffscreenCanvas(w, h)` bitmaps, keyed by their canvas id. They are
   * not part of the DOM; they exist until the window closes. */
  std::unordered_map<uint64_t, std::unique_ptr<xtgui::Canvas2D>> offscreen_canvases;
  /** The batch currently running: its callbacks have been swapped out of
   * `animation_frames`, and a collection triggered by one of them must still
   * see the rest. Kept on the record (not a local) so the GC root provider can
   * mark it. Empty except while `xt_gui_run_animation_frames` runs. */
  std::vector<XtGuiAnimationFrame> running_frames;
  int next_animation_frame_id = 1;
  /** Window capture requests, stream handles and in-flight GPU readback. */
  XtGuiCapture *capture = nullptr;
};

/** Resolve a window handle (`this`) to its record, or NULL for a foreign value. */
XtGuiWindow *xt_gui_window_from_this(xt_value thisValue);

/** The most recently created live window, or NULL when none is open. Error
 * reporting uses it because a throw can escape a callback with no window
 * argument. */
XtGuiWindow *xt_gui_primary_window(void);


/** The `document` handle for `win` (created on first use). */
xt_value xt_gui_document_handle(XtGuiWindow *win);
/** Node handle for `node` (created and cached on first use). */
xt_value xt_gui_node_handle(XtGuiWindow *win, const xtgui::Node *node);
/** Forget a node's slot and handle because it is about to be destroyed (a
 * removal that frees it, or `innerHTML = …` dropping the old children). Without
 * this the node table would keep a dangling pointer. */
void xt_gui_node_handle_forget(XtGuiWindow *win, const xtgui::Node *node);
/** Drop every cached handle/listener and bump the document generation. */
void xt_gui_handles_reset(XtGuiWindow *win);
/** Deliver `type` to element listeners along the propagation path. Returns
 * true when a listener called `preventDefault()` (the caller then skips the
 * default action). */
bool xt_gui_emit_dom_event(XtGuiWindow *win, const char *type, const xtgui::Node *target,
                           xt_value legacy_payload);
/** Synthesise a DOM event whose target is `target` (used by element.click()).
 * Returns true when a listener called `preventDefault()`. */
bool xt_gui_dispatch_to_node(XtGuiWindow *win, const xtgui::Node *target, const char *type);
/** Apply any pending DOM mutation (restyle/relayout) before a synchronous read. */
void xt_gui_flush_dom(XtGuiWindow *win);
/** Run every registered `<script data-xt-id>` body found in the document, in
 * document order, passing `(windowHandle, documentHandle)`. */
void xt_gui_run_scripts(XtGuiWindow *win);
/** GC root provider: mark every AOT-compiled `<script>` function in the
 * process-wide registry. Registered with the collector by `xt_register_script`. */
void xt_gui_script_gc_scan(void);
/** Shared prototype carrying the window methods. */
xt_value xt_gui_window_proto(void);
/** Install `on` / `off` / `addEventListener` / `removeEventListener` (the
 * listener options bag is parsed in `window_events.cpp`). */
void xt_gui_install_window_events(xt_value proto);
/** Release GPU claim + destroy the window and mark the record closed. */
void xt_gui_quit_window(XtGuiWindow *win);
/** Deliver `event` (no arguments) to handlers registered with `on`. */
void xt_gui_emit(XtGuiWindow *win, const char *event);
/** Deliver `event` with a single `payload` argument (input events). */
void xt_gui_emit_payload(XtGuiWindow *win, const char *event, xt_value payload);
/** Acquire a swapchain frame for `win` and clear it (placeholder paint). */
void xt_gui_render_window(XtGuiWindow *win);
/** Run every callback queued with `requestAnimationFrame` for the frame at
 * `timestamp_ms`, then clear the queue. */
void xt_gui_run_animation_frames(XtGuiWindow *win, double timestamp_ms);
/** Current logical window size (CSS viewport), in pixels. */
void xt_gui_window_viewport(XtGuiWindow *win, float *width, float *height);
/** The CSS-pixel to framebuffer-pixel scale of this window. */
float xt_gui_window_pixel_density(XtGuiWindow *win);
/** The `screen` object (display size and usable bounds), built once. */
xt_value xt_gui_screen_object(xt_value windowHandle);
/** Scroll the page to `(x, y)` (clamped to the content bounds), repaint and
 * notify live `matchMedia` lists. */
void xt_gui_scroll_to(XtGuiWindow *win, float x, float y);
/** The largest valid scroll offset for the current layout. */
void xt_gui_scroll_bounds(XtGuiWindow *win, float *max_x, float *max_y);
/** Re-evaluate every live `matchMedia` list (window resize / scroll). */
void xt_gui_media_lists_notify(XtGuiWindow *win);
/** `window.matchMedia(query)`: the cached live list for this window. */
xt_value xt_browser_media_list(xt_value window, const std::string &query);
/** `window.confirm` / `window.prompt` (native dialog only when
 * `XT_GUI_DIALOGS=1`; otherwise the message goes to stderr and the documented
 * default is returned). */
xt_value xt_browser_confirm(XtGuiWindow *win, int32_t argc, xt_value *argv);
xt_value xt_browser_prompt(XtGuiWindow *win, int32_t argc, xt_value *argv);
/** Install `scrollTo`/`scrollBy`/`scrollX`/`scrollY`/`focus`/`blur`. */
void xt_browser_install_window_navigation(xt_value proto);
/** CSS-like descriptor of the deepest element at (x, y), or `""` (test/debug). */
std::string xt_gui_hit_test(XtGuiWindow *win, float x, float y);
/** Synthesise a pointer event (`mousemove`/`mousedown`/`mouseup`/`click`).
 * `movement_x`/`movement_y` are the raw deltas carried by `movementX`/
 * `movementY`; real motion passes SDL's `xrel`/`yrel`. */
void xt_gui_dispatch_pointer(XtGuiWindow *win, const char *type, float x, float y, int button,
                             int clicks, float movement_x = 0.0f, float movement_y = 0.0f);
/** Enter pointer lock on `node`, or leave it when `node` is null. Returns
 * false when SDL cannot enable relative mouse mode. Fires `pointerlockchange`
 * on a state change. */
bool xt_gui_set_pointer_lock(XtGuiWindow *win, const xtgui::Node *node);
/** Leave pointer lock without firing an event (window close, document
 * replacement, or the locked element leaving the document). */
void xt_gui_pointer_lock_release(XtGuiWindow *win);
/** Fire `pointerlockerror` at `document` and `window` (the request failed). */
void xt_gui_pointer_lock_error(XtGuiWindow *win);
/** Synthesise a wheel event. */
void xt_gui_dispatch_wheel(XtGuiWindow *win, float x, float y, float delta_x, float delta_y);
/** Synthesise a key event (`keydown`/`keyup`). */
void xt_gui_dispatch_key(XtGuiWindow *win, const char *type, const char *key, const char *code);
/** Synthesise a key event with explicit modifier/repeat flags. */
void xt_gui_dispatch_key_with_modifiers(XtGuiWindow *win, const char *type, const char *key,
                                        const char *code, bool repeat, bool ctrl, bool shift,
                                        bool alt, bool meta);

/* -- form controls (`form_input.cpp`) ------------------------------------ */

/** Focus `node` (or clear focus when null). Updates the control's focused flag,
 * starts/stops SDL text input and repaints. Returns true when the focus moved. */
bool xt_gui_set_focus(XtGuiWindow *win, xtgui::Node *node);
/** Commit `text` as typed input to the focused editable control, dispatching
 * `keypress` then `input`. */
void xt_gui_text_input(XtGuiWindow *win, const char *text);
/** IME composing text update (`SDL_EVENT_TEXT_EDITING`): shows `text` at the
 * caret until the commit. */
void xt_gui_text_editing(XtGuiWindow *win, const char *text, int start, int length);
/** Synthesise a composition event (`compositionstart`/`update`/`end`). */
void xt_gui_composition_event(XtGuiWindow *win, const char *type, const char *data);
/** Default keydown action for the focused editable control (text editing,
 * clipboard, caret movement). Called after the DOM listeners did not cancel. */
void xt_gui_form_key_down(XtGuiWindow *win, xt_value payload);
/** Pointer default action (focus/caret placement, checkbox toggle, range drag). */
void xt_gui_form_pointer(XtGuiWindow *win, const char *type, xtgui::Node *node, float x, float y);
/** Run a control's activation behaviour (checkbox/radio toggle, select cycle). */
void xt_gui_form_activate(XtGuiWindow *win, xtgui::Node *node);
/** Move focus to the next (`forward`) / previous tabbable element. */
void xt_gui_focus_step(XtGuiWindow *win, bool forward);
/** Fire `submit` on a `<form>` (no navigation); `submitter` may be null. */
void xt_gui_form_submit_request(XtGuiWindow *win, xtgui::Node *form, xtgui::Node *submitter);
/** Reset every control in a `<form>` to its default value/checked state. */
void xt_gui_form_reset(XtGuiWindow *win, xtgui::Node *form);

/* -- window capture (`window_capture.cpp`) ------------------------------- */

/** Queued capture work or an in-flight download needs the frame pump to keep
 * running. */
int xt_gui_capture_has_work(void);
/** True when this window has a one-shot request or a due stream frame ready to
 * render into its offscreen target. */
int xt_gui_capture_wants_frame(XtGuiWindow *win);
/** Render the current composed frame to the offscreen target and start its
 * asynchronous download. Called by the frame renderer after uploads. */
void xt_gui_capture_render_frame(XtGuiWindow *win, float viewport_width,
                                 float viewport_height, float pixel_density);
/** Check completed GPU fences, deliver pixels/promises and release finished
 * downloads. Never waits for the GPU. */
void xt_gui_capture_poll(XtGuiWindow *win);
void xt_gui_capture_poll_all(void);
/** Render windows other than `skip` that have capture work; browser-style
 * pages do not have `run()` rendering every window for them. */
void xt_gui_capture_pump_others(XtGuiWindow *skip);
void xt_gui_capture_gc_scan(void);
/** Reject/error outstanding work and release this window's capture resources. */
void xt_gui_capture_shutdown(XtGuiWindow *win);

xt_value xt_gui_window_capture(xt_value self, xt_value env, int32_t argc,
                               xt_value *argv);
xt_value xt_gui_window_capture_pixels(xt_value self, xt_value env, int32_t argc,
                                      xt_value *argv);
xt_value xt_gui_window_capture_frames(xt_value self, xt_value env, int32_t argc,
                                      xt_value *argv);
/** Set a control's caret from a viewport x coordinate (click positioning). */
void xt_gui_form_focus_at(XtGuiWindow *win, xtgui::Node *node, float x);
/** Translate one physical key (SDL scancode/keycode + modifiers) to the browser
 * `key`/`code` names and dispatch it to the DOM and window listeners. */
void xt_gui_dispatch_physical_key(XtGuiWindow *win, const char *type, int scancode, int keycode,
                                  bool repeat, bool ctrl, bool shift, bool alt, bool meta,
                                  bool caps_lock);
/** Close every AudioContext's device and drop its graph. Called before
 * `SDL_Quit` so an AudioMixer's destructor never touches an SDL stream after
 * the audio subsystem was shut down. */
void xt_gui_audio_shutdown(void);

/** The decoder for one media element, opening it (and its `src`) on first use.
 * Returns `nullptr` for a non-media element or an unreadable source. */
xtgui::MediaPlayer *xt_gui_media_player(XtGuiWindow *win, const xtgui::Node *node);
/** Close and drop the decoder for one element (e.g. its `src` changed). */
void xt_gui_media_forget(XtGuiWindow *win, const xtgui::Node *node);
/** Reconcile the player table with the live DOM: open new `<video>`/`<audio>`
 * sources, drop players whose element is gone, and record decoded sizes so the
 * next layout gives a `<video>` its intrinsic box. */
void xt_gui_media_sync(XtGuiWindow *win);
/** Advance every decoder and dispatch the resulting DOM events. */
void xt_gui_media_tick(XtGuiWindow *win, double now_ms);
/** Release all decoders and their GPU textures (window close / `loadHTML`). */
void xt_gui_media_shutdown(XtGuiWindow *win);

/** The 2D context of a `<canvas>` element, creating it (at the element's
 * `width`/`height` attributes, 300x150 by default) on first use. */
xtgui::Canvas2D *xt_gui_canvas_get(XtGuiWindow *win, const xtgui::Node *node);
/** The existing 2D context of `node`, or null (no side effects). */
xtgui::Canvas2D *xt_gui_canvas_find(XtGuiWindow *win, const xtgui::Node *node);
/** Drop a node's canvas (called when its handle is forgotten). */
void xt_gui_canvas_forget(XtGuiWindow *win, const xtgui::Node *node);
/** Move a pre-load canvas into the live table when its pending element handle
 * binds. `handle` is the DOM handle that was used for `getContext("2d")`. */
void xt_gui_canvas_bind_pending(XtGuiWindow *win, const xtgui::Node *node, xt_value handle);

/** Publish live canvases to the document (sizes + render ids) so layout and
 * paint see them; creates a context for a canvas that has none yet. */
void xt_gui_canvas_sync(XtGuiWindow *win);
/** Release every canvas of `win` (window close / `loadHTML`). */
void xt_gui_canvas_shutdown(XtGuiWindow *win);

#endif /* __cplusplus */

#endif /* XT_GUI_ENGINE_H */
