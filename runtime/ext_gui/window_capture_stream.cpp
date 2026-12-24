/*
 * xbintsc GUI engine — deferred results and the pull-driven frame stream used
 * by window capture.
 */

#include "window_capture_internal.h"

#include <cmath>
#include <memory>

using namespace guidev;

std::unordered_map<uint32_t, Deferred *> g_deferreds;
static uint32_t g_next_deferred = 1;

xt_value xt_capture_string(const char *text) { return xt_string_from_cstr(text); }

xt_value xt_capture_error(const char *message) {
  xt_value text = xt_string_from_cstr(message);
  return xt_error_ctor_by_name(xt_string_from_cstr("Error"), 1, &text);
}

void xt_capture_settle(Deferred *deferred, bool rejected, xt_value value) {
  if (deferred == nullptr) return;
  if (g_deferreds.erase(deferred->id) == 0) return;
  xt_value fn = rejected ? deferred->reject : deferred->resolve;
  if (XT_IS_FUNCTION(fn)) xt_call_with_this(fn, XT_UNDEFINED, 1, &value);
  delete deferred;
}

static xt_value deferred_executor(xt_value self, xt_value env, int32_t argc, xt_value *argv) {
  (void)self;
  const uint32_t id = (uint32_t)xt_to_number(xt_closure_env(env, 0));
  auto found = g_deferreds.find(id);
  if (found != g_deferreds.end() && argc >= 2) {
    found->second->resolve = xt_arg(argc, argv, 0);
    found->second->reject = xt_arg(argc, argv, 1);
  }
  return XT_UNDEFINED;
}

xt_value xt_capture_new_deferred(Deferred **out) {
  Deferred *deferred = new Deferred();
  deferred->id = g_next_deferred++;
  g_deferreds[deferred->id] = deferred;
  xt_value captured[1] = {xt_number((double)deferred->id)};
  xt_value executor = xt_closure_new((void *)deferred_executor, 1, captured);
  xt_value promise = xt_promise_ctor(1, &executor);
  *out = deferred;
  return promise;
}

namespace {

xt_value capture_stream_pull(xt_value self, xt_value env, int32_t argc, xt_value *argv) {
  (void)self;
  const int index = (int)xt_to_number(xt_closure_env(env, 0));
  const uint32_t id = (uint32_t)xt_to_number(xt_closure_env(env, 1));
  if (index < 0 || index >= g_window_count || argc < 1) return xt_promise_resolve(XT_UNDEFINED);
  XtGuiWindow *win = &g_windows[index];
  if (win->capture == nullptr) return xt_promise_resolve(XT_UNDEFINED);
  CaptureStream *stream = xt_capture_stream_by_id(win->capture, id);
  if (stream == nullptr || stream->canceled || stream->closed || stream->pending) {
    return xt_promise_resolve(XT_UNDEFINED);
  }
  stream->controller = xt_arg(argc, argv, 0);
  stream->pending = true;
  Deferred *deferred = nullptr;
  xt_value promise = xt_capture_new_deferred(&deferred);
  stream->pull = deferred;
  CaptureJob job;
  job.kind = JobKind::Stream;
  job.stream_id = id;
  win->capture->pending.push_back(job);
  xt_browser_schedule_frame();
  return promise;
}

xt_value capture_stream_cancel(xt_value self, xt_value env, int32_t argc, xt_value *argv) {
  (void)self;
  (void)argc;
  (void)argv;
  const int index = (int)xt_to_number(xt_closure_env(env, 0));
  const uint32_t id = (uint32_t)xt_to_number(xt_closure_env(env, 1));
  if (index < 0 || index >= g_window_count || g_windows[index].capture == nullptr) {
    return XT_UNDEFINED;
  }
  xt_capture_cancel_stream(g_windows[index].capture, id);
  return XT_UNDEFINED;
}

}  // namespace

xt_value xt_gui_window_capture_frames(xt_value self, xt_value env, int32_t argc,
                                      xt_value *argv) {
  (void)env;
  XtGuiWindow *win = xt_gui_window_from_this(self);
  if (win == nullptr || !win->open || (win->window == nullptr && !win->headless) ||
      g_device == nullptr) {
    xt_throw(xt_capture_error("window capture: the window is not open"));
    return XT_UNDEFINED;
  }
  double fps = 30.0;
  if (argc >= 1 && XT_IS_OBJECT(xt_arg(argc, argv, 0))) {
    xt_value value = xt_object_get_cstr(xt_arg(argc, argv, 0), "fps");
    if (!XT_IS_UNDEFINED(value)) {
      if (!XT_IS_NUMBER(value)) {
        xt_value text = xt_capture_string("window capture: fps must be a number");
        xt_throw(xt_error_ctor_by_name(xt_capture_string("TypeError"), 1, &text));
        return XT_UNDEFINED;
      }
      fps = xt_to_number(value);
      if (!(fps > 0.0) || !std::isfinite(fps)) {
        xt_value text =
            xt_capture_string("window capture: fps must be a positive finite number");
        xt_throw(xt_error_ctor_by_name(xt_capture_string("RangeError"), 1, &text));
        return XT_UNDEFINED;
      }
    }
  }
  XtGuiCapture *capture = xt_capture_for_window(win);
  auto stream = std::make_unique<CaptureStream>();
  stream->id = capture->next_stream++;
  stream->interval_ms = 1000.0 / fps;
  const uint32_t id = stream->id;
  capture->streams.push_back(std::move(stream));

  const int index = (int)(win - g_windows);
  xt_value captured[2] = {xt_number((double)index), xt_number((double)id)};
  xt_value source = xt_object_new();
  xt_object_set(source, xt_capture_string("pull"),
                xt_closure_new((void *)capture_stream_pull, 2, captured));
  xt_object_set(source, xt_capture_string("cancel"),
                xt_closure_new((void *)capture_stream_cancel, 2, captured));
  xt_value strategy = xt_object_new();
  xt_object_set(strategy, xt_capture_string("highWaterMark"), xt_number(0.0));
  xt_value args[2] = {source, strategy};
  return xt_readable_stream_ctor(2, args);
}
