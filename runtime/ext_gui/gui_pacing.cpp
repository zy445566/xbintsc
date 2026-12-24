/*
 * xbintsc GUI engine — pacing for the programme-owned `run()` loop.
 *
 * The frame period follows a display when there is a native window and falls
 * back to 60 Hz for headless pages. Waiting still gives timers, sockets and
 * promise reactions time to run.
 */

#include "gui_internal.h"

using namespace guidev;

namespace {

bool any_window_open() {
  for (int i = 0; i < g_window_count; i++) {
    if (g_windows[i].open) return true;
  }
  return false;
}

}  // namespace

double xt_gui_run_frame_period_ms(void) {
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

void xt_gui_wait_for_frame(uint64_t deadline_ns) {
  for (;;) {
    if (g_quit || !any_window_open()) return;
    const uint64_t now = SDL_GetTicksNS();
    if (now >= deadline_ns) return;
    uint64_t remaining_ms = (deadline_ns - now) / 1000000ull;
    if (remaining_ms > 4) remaining_ms = 4;
    bool has_native_window = false;
    for (int i = 0; i < g_window_count; i++) {
      if (g_windows[i].open && g_windows[i].window != NULL) {
        has_native_window = true;
        break;
      }
    }
    if (has_native_window) {
      SDL_Event event;
      if (SDL_WaitEventTimeout(&event, (Sint32)remaining_ms)) {
        handle_event(&event);
        while (SDL_PollEvent(&event)) handle_event(&event);
      }
    } else {
      SDL_Delay((Uint32)remaining_ms);
    }
    xt_loop_poll(0);
    xt_drain_microtasks();
    xt_promise_report_unhandled();
  }
}
