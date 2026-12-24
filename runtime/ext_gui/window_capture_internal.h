/*
 * xbintsc GUI engine — shared state for window capture, its promise work and
 * the pull-driven frame stream.
 */
#ifndef XT_GUI_WINDOW_CAPTURE_INTERNAL_H
#define XT_GUI_WINDOW_CAPTURE_INTERNAL_H

#include "gui_internal.h"
#include "renderer.h"

#include <cstdint>
#include <deque>
#include <memory>
#include <unordered_map>
#include <vector>

extern "C" xt_value xt_readable_stream_ctor(int32_t argc, xt_value *argv);

struct Deferred {
  uint32_t id = 0;
  xt_value resolve = XT_UNDEFINED;
  xt_value reject = XT_UNDEFINED;
};

extern std::unordered_map<uint32_t, Deferred *> g_deferreds;

xt_value xt_capture_string(const char *text);
xt_value xt_capture_error(const char *message);
/** Make a promise whose resolver can be called from a later frame tick. */
xt_value xt_capture_new_deferred(Deferred **out);
void xt_capture_settle(Deferred *deferred, bool rejected, xt_value value);

enum class JobKind { Pixels, Png, Stream };

struct CaptureJob {
  JobKind kind = JobKind::Pixels;
  Deferred *deferred = nullptr;
  uint32_t stream_id = 0;
};

struct CaptureStream {
  uint32_t id = 0;
  double interval_ms = 1000.0 / 30.0;
  /** Earliest monotonic time at which the next frame may be captured. */
  double next_ms = 0.0;
  int sequence = 0;
  bool canceled = false;
  bool closed = false;
  bool pending = false;
  xt_value controller = XT_UNDEFINED;
  Deferred *pull = nullptr;
};

struct XtGuiCapture {
  std::deque<CaptureJob> pending;
  std::vector<CaptureJob> inflight;
  std::vector<std::unique_ptr<CaptureStream>> streams;
  uint32_t next_stream = 1;
  SDL_GPUTexture *texture = nullptr;
  int texture_width = 0;
  int texture_height = 0;
  SDL_GPUTextureFormat texture_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  SDL_GPUTransferBuffer *download = nullptr;
  uint32_t download_size = 0;
  SDL_GPUFence *fence = nullptr;
  bool reading = false;
  int width = 0;
  int height = 0;
  double timestamp = 0.0;
};

XtGuiCapture *xt_capture_for_window(XtGuiWindow *win);
CaptureStream *xt_capture_stream_by_id(XtGuiCapture *capture, uint32_t id);
void xt_capture_fail_stream(XtGuiCapture *capture, uint32_t id, xt_value error);
void xt_capture_cancel_stream(XtGuiCapture *capture, uint32_t id);

#endif /* XT_GUI_WINDOW_CAPTURE_INTERNAL_H */
