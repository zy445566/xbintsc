/*
 * xbintsc GUI engine — process-level state and the main loop.
 *
 * One SDL_GPU device is shared by every window. `xt_gui_run` owns the UI
 * thread: each frame it pumps SDL events, renders every open window, then
 * services the xbintsc reactor (`xt_loop_poll(0)`) and promise microtasks so
 * sockets, timers and `await` keep working inside a GUI program.
 *
 * The engine is deliberately free of any compiler knowledge: it only uses the
 * public runtime ABI (`rt.h`).
 *
 * Input dispatch and per-frame rendering live in `gui_events.cpp`; the shared
 * process state is declared in `gui_internal.h`.
 */

#include "gui_internal.h"

#include "image_api.h"
#include "paint.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

namespace guidev {

SDL_GPUDevice *g_device = NULL;
int g_sdl_initialized = 0;
int g_quit = 0;
/** Set while `run()` owns the frame loop, so the browser frame pump in
 * `browser_loop.cpp` does not render the same window twice per tick. */
int g_run_active = 0;
XtGuiWindow g_windows[XT_GUI_MAX_WINDOWS];
int g_window_count = 0;
/** Set when a window was opened implicitly (a browser global was read before
 * `createWindow`), so the next `createWindow` adopts it. */
int g_implicit_window = 0;

/* The application icon is decoded and applied by the optional `images` feature
 * (`XtImageApi::apply_icon`), which is forced on when an icon is configured.
 * Keeping it there lets a text-only program drop SDL's surface/blit code. */

/* -- garbage collector roots ---------------------------------------------- */

/**
 * GC root provider: the engine caches `xt_value`s in C++ containers that the
 * mark-sweep collector cannot see — per-window element handles, element
 * listeners, the document handle and the queued/currently-running
 * `requestAnimationFrame` callbacks. Rooting the window object alone does not
 * reach these (they are not its properties), so without this provider a
 * collection frees values the engine still uses and the next frame or DOM read
 * crashes. The process-wide AOT `<script>` registry registers its own
 * provider (`xt_gui_script_gc_scan`).
 */
static void xt_gui_gc_scan_roots(void) {
  for (int i = 0; i < g_window_count; i++) {
    const XtGuiWindow &win = g_windows[i];
    xt_gc_mark_value(win.object);
    xt_gc_mark_value(win.document_object);
    for (const auto &entry : win.node_handles) xt_gc_mark_value(entry.second);
    for (const auto &entry : win.node_listeners) {
      for (const XtGuiNodeListener &listener : entry.second) {
        xt_gc_mark_value(listener.fn);
        xt_gc_mark_value(listener.signal);
      }
    }
    for (const XtGuiWindowListener &listener : win.window_listeners) {
      xt_gc_mark_value(listener.fn);
      xt_gc_mark_value(listener.signal);
    }
    for (const XtGuiAnimationFrame &frame : win.animation_frames) xt_gc_mark_value(frame.fn);
    for (const XtGuiAnimationFrame &frame : win.running_frames) xt_gc_mark_value(frame.fn);
    for (const xt_value list : win.media_lists) xt_gc_mark_value(list);
  }
  xt_gui_capture_gc_scan();
}

/* -- initialisation ------------------------------------------------------- */

/**
 * Exit status for "this host cannot run a GUI program": no video driver, or no
 * GPU device the SDL_GPU backends accept. It is deliberately distinct from a
 * failed program so a CI script (or a user) can skip the run instead of
 * reporting a crash. 77 is the autotools "skip" convention; `ci.yml` treats it
 * that way for the provisional macOS job.
 */
const int kGuiUnavailableExit = 77;

/** Report a window that could not be created as a JavaScript `Error`. Returning
 * `undefined` used to surface one line later as `Cannot read properties of
 * undefined (reading 'on')`, which hid the real diagnostic. */
static void throw_gui_error(const char *message) {
  xt_value text = xt_string_from_cstr(message);
  xt_throw(xt_error_ctor_by_name(xt_string_from_cstr("Error"), 1, &text));
}

static void ensure_init(void) {
  if (g_sdl_initialized) return;
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    fprintf(stderr, "xt_gui: SDL_Init failed: %s\n", SDL_GetError());
    fprintf(stderr,
            "xt_gui: the GUI extension needs a display (or a virtual one such as Xvfb); "
            "exiting with status %d.\n",
            kGuiUnavailableExit);
    exit(kGuiUnavailableExit);
  }
  /* Accept every shader format so the same code runs on Metal, Vulkan and
   * D3D12; the backend only needs the one it supports. The engine ships MSL,
   * SPIR-V and DXIL shaders accordingly, and picks the matching one in
   * `renderer_shaders.h`. */
  SDL_GPUShaderFormat formats =
      SDL_GPU_SHADERFORMAT_MSL | SDL_GPU_SHADERFORMAT_SPIRV | SDL_GPU_SHADERFORMAT_DXIL;
  /* `XT_GUI_VK_DEBUG=1` asks SDL for a debug GPU device: the Vulkan backend
   * then enables the Khronos validation layers, which is how an invalid command
   * that loses the device is located. */
  const char *debug_env = SDL_getenv("XT_GUI_VK_DEBUG");
  const bool debug_device = debug_env != nullptr && debug_env[0] != '\0' && debug_env[0] != '0';
  g_device = SDL_CreateGPUDevice(formats, debug_device, NULL);
  if (g_device == NULL) {
    fprintf(stderr, "xt_gui: SDL_CreateGPUDevice failed: %s\n", SDL_GetError());
    fprintf(stderr,
            "xt_gui: the GUI extension needs a Metal (macOS), Vulkan or D3D12 device; "
            "this host does not provide a usable one. Exiting with status %d.\n",
            kGuiUnavailableExit);
    SDL_Quit();
    exit(kGuiUnavailableExit);
  }
  /* Registered only once a window can exist: a failed init has nothing to
   * mark, and a caller that cannot retry never needs a second provider. */
  xt_gc_register_root_provider(xt_gui_gc_scan_roots);
  xt_gui_install_error_handlers();
  g_sdl_initialized = 1;
}

/* -- window lookup -------------------------------------------------------- */

static XtGuiWindow *window_by_object(xt_value object) {
  xt_value index_value = xt_object_get_cstr(object, "__xt_gui_index");
  if (!XT_IS_NUMBER(index_value)) return NULL;
  int index = (int)xt_to_number(index_value);
  if (index < 0 || index >= g_window_count) return NULL;
  return &g_windows[index];
}

}  // namespace guidev

using namespace guidev;

const char *xt_gui_driver(void) {
  if (g_device == NULL) return "";
  const char *driver = SDL_GetGPUDeviceDriver(g_device);
  return driver != NULL ? driver : "";
}

XtGuiWindow *xt_gui_window_from_this(xt_value thisValue) {
  return window_by_object(thisValue);
}

XtGuiWindow *xt_gui_primary_window(void) {
  for (int i = g_window_count - 1; i >= 0; i--) {
    if (g_windows[i].open) return &g_windows[i];
  }
  return NULL;
}

void xt_gui_quit_window(XtGuiWindow *win) {
  if (win == NULL || !win->open) return;
  win->open = 0;
  xt_gui_capture_shutdown(win);
  xt_gui_emit(win, "close");
  win->animation_frames.clear();
  win->media_lists.clear();
  win->media_lists_by_query.clear();
  win->window_listeners.clear();
  xt_gui_pointer_lock_release(win);
  xt_gui_media_shutdown(win);
  xt_gui_canvas_shutdown(win);
  xt_gui_handles_reset(win);
  win->document_object = XT_UNDEFINED;
  win->document.reset();
  win->html.clear();
  win->display_list.clear();
  if (g_device != NULL) {
    xt_gui_geometry_destroy(g_device, &win->geometry);
    xt_gui_geometry_destroy(g_device, &win->text_geometry);
    xt_gui_geometry_destroy(g_device, &win->image_geometry);
  }
  if (win->window != NULL && g_device != NULL) {
    SDL_ReleaseWindowFromGPUDevice(g_device, win->window);
  }
  if (win->window != NULL) SDL_DestroyWindow(win->window);
  win->window = NULL;
}

void xt_gui_window_viewport(XtGuiWindow *win, float *width, float *height) {
  int w = win->width;
  int h = win->height;
  if (win->window != NULL) SDL_GetWindowSize(win->window, &w, &h);
  if (width != NULL) *width = (float)w;
  if (height != NULL) *height = (float)h;
}

/* -- createWindow(options) ------------------------------------------------ */

static const char *xt_gui_string_or(xt_value value, const char *fallback) {
  if (!XT_IS_STRING(value)) return fallback;
  return xt_string_data(value);
}

static int xt_gui_int_or(xt_value value, int fallback) {
  if (!XT_IS_NUMBER(value)) return fallback;
  return (int)xt_to_number(value);
}

/* Build (and record) one window. Shared by `createWindow` and the implicit
 * window a page written against `window`/`document` gets on first access. */
static XtGuiWindow *create_window_record(const char *title, int width, int height,
                                         bool high_density, SDL_WindowFlags extra_flags) {
  if (g_window_count >= XT_GUI_MAX_WINDOWS) {
    fprintf(stderr, "xt_gui: too many windows (max %d)\n", XT_GUI_MAX_WINDOWS);
    return NULL;
  }
  SDL_WindowFlags flags = extra_flags;
  if (high_density) flags |= SDL_WINDOW_HIGH_PIXEL_DENSITY;
  SDL_Window *window = SDL_CreateWindow(title, width, height, flags);
  if (window == NULL) {
    fprintf(stderr, "xt_gui: SDL_CreateWindow failed: %s\n", SDL_GetError());
    return NULL;
  }
  if (!SDL_ClaimWindowForGPUDevice(g_device, window)) {
    fprintf(stderr, "xt_gui: SDL_ClaimWindowForGPUDevice failed: %s\n", SDL_GetError());
    SDL_DestroyWindow(window);
    return NULL;
  }
  if (const XtImageApi *images = xt_image_api()) images->apply_icon(window);

  int index = g_window_count++;
  XtGuiWindow *record = &g_windows[index];
  record->window = window;
  record->open = 1;
  record->ready = 0;
  record->present_dirty = 1;
  record->expose_pending = 0;
  record->present_deferred = 0;
  record->capture = nullptr;
  record->sync_dirty = 1;
  record->pointer_lock_node = nullptr;
  record->width = width;
  record->height = height;
  record->html.clear();
  record->document.reset();
  record->geometry = XtGuiGeometry();
  record->text_geometry = XtGuiGeometry();
  record->image_geometry = XtGuiGeometry();
  record->last_frame_ms = 0.0;
  record->animation_frames.clear();
  record->media_players.clear();
  record->next_animation_frame_id = 1;
  record->scroll_x = 0.0f;
  record->scroll_y = 0.0f;
  record->focused = 0;
  record->media_lists.clear();
  record->media_lists_by_query.clear();
  record->background[0] = 0.08f;
  record->background[1] = 0.09f;
  record->background[2] = 0.11f;
  record->background[3] = 1.0f;

  xt_value object = xt_object_new_with_proto(xt_gui_window_proto());
  record->object = object;
  xt_object_set(object, xt_string_from_cstr("__xt_gui_index"), xt_number((double)index));
  xt_object_set(object, xt_string_from_cstr("__xt_gui_html"), xt_string_from_cstr(""));
  xt_object_set(object, xt_string_from_cstr("__xt_gui_events"), xt_object_new());
  /* Present-but-null handler properties, like a browser window: a feature
   * probe gets "object" instead of "undefined", and assigning a function is a
   * plain property write. */
  xt_object_set(object, xt_string_from_cstr("onerror"), XT_NULL);
  xt_object_set(object, xt_string_from_cstr("onunhandledrejection"), XT_NULL);
  /* The engine owns a graph of values on the window's behalf — element
   * handles (`node_handles`), their event listeners and the queued animation
   * frame closures. Most of them are referenced from TypeScript too, but not
   * all: a handle the script queried once and dropped (or one only reachable
   * through an ancestor element) would otherwise be collected while the engine
   * still uses it, which is a use-after-free. Rooting the window object makes
   * everything hanging off it reachable. */
  xt_gc_add_root(&record->object);
  return record;
}

/** The window `window`/`document` refer to: the most recent live one, created
 * on demand. A page that reads `window.innerWidth` while its modules
 * initialize therefore has a real window before `createWindow` runs — and
 * `createWindow` then *adopts* it (see below) instead of opening a second one. */
xt_value xt_gui_ensure_window(void) {
  for (int i = g_window_count - 1; i >= 0; i--) {
    if (g_windows[i].open) return g_windows[i].object;
  }
  ensure_init();
  XtGuiWindow *record =
      create_window_record("xbintsc gui", 800, 600, true, SDL_WINDOW_RESIZABLE);
  if (record == NULL) {
    throw_gui_error("xbintsc gui: could not open the implicit window (see the diagnostic above)");
    return XT_UNDEFINED;
  }
  g_implicit_window = 1;
  return record->object;
}

extern "C" xt_value xt_gui_create_window(int32_t argc, xt_value *argv) {
  ensure_init();

  const char *title = "xbintsc gui";
  int width = 800;
  int height = 600;
  bool high_density = true;
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
  bool has_x = false;
  bool has_y = false;
  bool has_opacity = false;
  int x = 0;
  int y = 0;
  float opacity = 1.0f;
  bool maximized = false;
  bool minimized = false;
  auto option_bool = [](xt_value options, const char *name, bool fallback) {
    xt_value value = xt_object_get_cstr(options, name);
    return XT_IS_BOOL(value) ? (xt_truthy(value) != 0) : fallback;
  };
  auto option_number = [](xt_value options, const char *name, bool *present, double fallback) {
    xt_value value = xt_object_get_cstr(options, name);
    if (!XT_IS_NUMBER(value)) return fallback;
    *present = true;
    return xt_to_number(value);
  };
  xt_value options = xt_arg(argc, argv, 0);
  if (XT_IS_OBJECT(options)) {
    title = xt_gui_string_or(xt_object_get_cstr(options, "title"), title);
    width = xt_gui_int_or(xt_object_get_cstr(options, "width"), width);
    height = xt_gui_int_or(xt_object_get_cstr(options, "height"), height);
    xt_value density = xt_object_get_cstr(options, "highDensity");
    if (!XT_IS_UNDEFINED(density)) high_density = xt_truthy(density);
    /* Window flags and placement: the rest of the options object used to be
     * ignored, which made `{ resizable: false }` or `{ borderless: true }`
     * silently open a plain window. */
    if (!option_bool(options, "resizable", true)) flags &= ~SDL_WINDOW_RESIZABLE;
    if (option_bool(options, "borderless", false)) flags |= SDL_WINDOW_BORDERLESS;
    if (option_bool(options, "alwaysOnTop", false)) flags |= SDL_WINDOW_ALWAYS_ON_TOP;
    if (option_bool(options, "hidden", false)) flags |= SDL_WINDOW_HIDDEN;
    if (option_bool(options, "fullscreen", false)) flags |= SDL_WINDOW_FULLSCREEN;
    x = (int)option_number(options, "x", &has_x, 0);
    y = (int)option_number(options, "y", &has_y, 0);
    opacity = (float)option_number(options, "opacity", &has_opacity, 1.0);
    maximized = option_bool(options, "maximized", false);
    minimized = option_bool(options, "minimized", false);
  } else if (XT_IS_STRING(options)) {
    title = xt_string_data(options);
    width = xt_gui_int_or(xt_arg(argc, argv, 1), width);
    height = xt_gui_int_or(xt_arg(argc, argv, 2), height);
  }

  /* A global (`window.innerWidth` while the page's modules initialize) already
   * opened a window for this program; make it *the* window instead of leaving
   * an invisible one behind. */
  if (g_implicit_window != 0) {
    g_implicit_window = 0;
    XtGuiWindow *record = &g_windows[0];
    SDL_SetWindowTitle(record->window, title);
    SDL_SetWindowSize(record->window, width, height);
    /* `SDL_SetWindowSize` only *requests* the new size. The X11 and Wayland
     * backends send the request and learn the result from the server's resize
     * event, so until that event is pumped `SDL_GetWindowSize` still reports
     * the implicit window's 800x600 — which is what `innerWidth`/`innerHeight`
     * (and `loadHTML`'s initial layout) read. A page that asks for its viewport
     * in the first frame would then race the server and see the old size, a
     * flake that CI saw under Xvfb. Settle the request here; the call is
     * bounded by the backend's own timeout (100 ms on X11). */
    SDL_SyncWindow(record->window);
    record->width = width;
    record->height = height;
    return record->object;
  }

  XtGuiWindow *record = create_window_record(title, width, height, high_density, flags);
  if (record == NULL) {
    throw_gui_error("xbintsc gui: could not open a window (see the diagnostic above)");
    return XT_UNDEFINED;
  }
  if (has_x || has_y) SDL_SetWindowPosition(record->window, has_x ? x : SDL_WINDOWPOS_CENTERED,
                                            has_y ? y : SDL_WINDOWPOS_CENTERED);
  if (has_opacity) SDL_SetWindowOpacity(record->window, opacity);
  if (maximized) SDL_MaximizeWindow(record->window);
  if (minimized) SDL_MinimizeWindow(record->window);
  return record->object;
}

/* -- run() / quit() ------------------------------------------------------- */

/* Poll and dispatch pending SDL events once. `run()` owns the loop for a program
 * that calls it; a *browser-style* page (one that drives itself from
 * `requestAnimationFrame` and never calls `run`) is pumped from the runtime's
 * timer queue instead, and needs the same input dispatch per frame. */
extern "C" int xt_gui_run_active(void) { return g_run_active; }

extern "C" void xt_gui_pump_events(void) {
  SDL_Event event;
  while (SDL_PollEvent(&event)) handle_event(&event);
}

namespace {

/** True while at least one window is still open (the loop's exit condition). */
bool any_window_open() {
  for (int i = 0; i < g_window_count; i++) {
    if (g_windows[i].open) return true;
  }
  return false;
}

/**
 * The frame period `run()` paces to, in milliseconds; 0 means "uncapped" and
 * restores the old busy loop.
 *
 * `XT_GUI_FRAME_MS` overrides: `0` disables pacing (tests/benchmarks that want
 * the historical behaviour), a positive value fixes the period. Otherwise the
 * loop follows the display refresh rate of the newest open window, falling back
 * to 60 Hz when the backend cannot report a mode. Cached on first use: the
 * period is a property of the session, not of a frame.
 */
double run_frame_period_ms() {
  static double cached = -1.0;
  if (cached >= 0.0) return cached;
  const char *env = SDL_getenv("XT_GUI_FRAME_MS");
  if (env != NULL && env[0] != '\0') {
    const double requested = SDL_atof(env);
    if (!(requested > 0.0)) {
      cached = 0.0;
    } else if (requested < 1.0) {
      cached = 1.0;
    } else if (requested > 1000.0) {
      cached = 1000.0;
    } else {
      cached = requested;
    }
    return cached;
  }
  float refresh = 0.0f;
  for (int i = g_window_count - 1; i >= 0; i--) {
    if (!g_windows[i].open || g_windows[i].window == NULL) continue;
    const SDL_DisplayMode *mode =
        SDL_GetCurrentDisplayMode(SDL_GetDisplayForWindow(g_windows[i].window));
    if (mode != NULL && mode->refresh_rate > refresh) refresh = mode->refresh_rate;
  }
  cached = refresh > 0.0f ? 1000.0 / (double)refresh : 1000.0 / 60.0;
  return cached;
}

/**
 * Block until `deadline_ns`, still dispatching SDL events and servicing the
 * runtime's timers/microtasks.
 *
 * The old loop ran `SDL_Delay(1)` between frames and drained rAF callbacks on
 * every iteration: a page that drives itself ran its logic, WebGL recording and
 * DOM updates hundreds of times per second (and the GPU was asked to render
 * frames the compositor never showed). This wait makes the loop behave like a
 * browser's vsync tick: the page gets one frame per display refresh, and the
 * CPU sleeps instead of spinning. Slices cap the timer/input latency at 4 ms.
 */
void wait_for_frame(uint64_t deadline_ns) {
  for (;;) {
    if (g_quit || !any_window_open()) return;
    const uint64_t now = SDL_GetTicksNS();
    if (now >= deadline_ns) return;
    uint64_t remaining_ms = (deadline_ns - now) / 1000000ull;
    if (remaining_ms > 4) remaining_ms = 4;
    SDL_Event event;
    if (SDL_WaitEventTimeout(&event, (Sint32)remaining_ms)) {
      handle_event(&event);
      while (SDL_PollEvent(&event)) handle_event(&event);
    }
    xt_loop_poll(0);
    xt_drain_microtasks();
    xt_promise_report_unhandled();
  }
}

}  // namespace

extern "C" xt_value xt_gui_run(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  /* Test/CI hook: exit after N ms even if windows are open. */
  Uint64 deadline = 0;
  const char *autoclose = SDL_getenv("XT_GUI_AUTOCLOSE_MS");
  if (autoclose != NULL && autoclose[0] != '\0') {
    deadline = SDL_GetTicks() + (Uint64)SDL_atoi(autoclose);
  }
  g_run_active = 1;
  const double period_ms = run_frame_period_ms();
  uint64_t next_frame_ns = 0;
  while (!g_quit) {
    /* Wait for the display refresh before starting the next frame. The first
     * frame runs immediately. A frame that overran its slot does not make the
     * next one wait: `next_frame_ns` is clamped to now below. */
    if (period_ms > 0.0 && next_frame_ns != 0) {
      wait_for_frame(next_frame_ns);
      if (g_quit) break;
    }
    const uint64_t frame_start_ns = SDL_GetTicksNS();
    SDL_Event event;
    int had_event = 0;
    while (SDL_PollEvent(&event)) {
      had_event = 1;
      handle_event(&event);
    }

    int open = 0;
    for (int i = 0; i < g_window_count; i++) {
      if (!g_windows[i].open) continue;
      open++;
      xt_gui_render_window(&g_windows[i]);
    }
    xt_gui_capture_poll_all();
    if (open == 0) break;

    /* Let sockets, timers and promise continuations make progress between
     * frames. `xt_loop_poll(0)` is non-blocking. */
    xt_loop_poll(0);
    xt_drain_microtasks();
    /* Rejections nobody observed become window `unhandledrejection` events;
     * the installed handler suppresses the process-killing default. */
    xt_promise_report_unhandled();

    if (deadline != 0 && SDL_GetTicks() >= deadline) break;
    if (period_ms > 0.0) {
      const uint64_t period_ns = (uint64_t)(period_ms * 1000000.0);
      next_frame_ns = frame_start_ns + period_ns;
      const uint64_t now = SDL_GetTicksNS();
      /* Behind schedule: run the next frame now instead of accumulating a
       * growing debt (this is the "as fast as it can" path for a page slower
       * than the refresh rate). */
      if (next_frame_ns < now) next_frame_ns = now;
    } else if (!had_event) {
      SDL_Delay(1);
    }
  }

  g_run_active = 0;
  SDL_GPUDevice *device = g_device;
  if (device != NULL) {
    SDL_WaitForGPUIdle(device);
    for (int i = 0; i < g_window_count; i++) {
      if (g_windows[i].open) xt_gui_quit_window(&g_windows[i]);
    }
    xt_gui_renderer_destroy(device);
    SDL_DestroyGPUDevice(device);
    g_device = NULL;
  }
  /* Audio streams belong to SDL, so close them before quitting the audio
   * subsystem; otherwise a still-live AudioMixer's destructor runs after
   * `SDL_Quit` and touches freed SDL state. */
  xt_gui_audio_shutdown();
  if (g_sdl_initialized) {
    SDL_Quit();
    g_sdl_initialized = 0;
  }
  /* Drop the decoded-image caches (including parsed SVG documents) now that
   * the GPU textures that referenced them are gone. */
  if (const XtImageApi *images = xt_image_api()) images->shutdown();
  g_window_count = 0;
  return XT_UNDEFINED;
}

extern "C" xt_value xt_gui_quit(int32_t argc, xt_value *argv) {
  (void)argc;
  (void)argv;
  g_quit = 1;
  for (int i = 0; i < g_window_count; i++) {
    if (g_windows[i].open) xt_gui_quit_window(&g_windows[i]);
  }
  /* A browser-style page never enters `xt_gui_run`, so stop its audio here
   * too instead of leaving the device open until process exit. */
  xt_gui_audio_shutdown();
  return XT_UNDEFINED;
}
