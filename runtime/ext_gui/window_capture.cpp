/*
 * xbintsc GUI engine — screenshots and live frames from a window's page.
 *
 * A capture is an extra render of a frame that the normal compositor has just
 * prepared. Drawing it into a window-format texture works without a swapchain
 * image, which is why a hidden, minimized or occluded window can still be
 * captured. The texture is copied to a download buffer, submitted with a fence
 * and collected on a later tick; the page loop never waits for the GPU.
 */

#include "gui_internal.h"
#include "png_encode.h"
#include "renderer.h"
#include "window_capture_internal.h"

#include <cmath>
#include <cstdint>
#include <cstring>
#include <deque>
#include <memory>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

using namespace guidev;

namespace {

XtGuiCapture &capture_for(XtGuiWindow *win) {
  if (win->capture == nullptr) win->capture = new XtGuiCapture();
  return *win->capture;
}

CaptureStream *stream_by_id(XtGuiCapture *capture, uint32_t id) {
  for (const auto &stream : capture->streams) {
    if (stream->id == id) return stream.get();
  }
  return nullptr;
}

void fail_stream(XtGuiCapture *capture, uint32_t id, xt_value error) {
  CaptureStream *stream = stream_by_id(capture, id);
  if (stream == nullptr || stream->closed) return;
  stream->closed = true;
  stream->pending = false;
  if (XT_IS_OBJECT(stream->controller)) {
    xt_call_method(stream->controller, xt_capture_string("error"), 1, &error);
  }
  stream->controller = XT_UNDEFINED;
  Deferred *pull = stream->pull;
  stream->pull = nullptr;
  xt_capture_settle(pull, false, XT_UNDEFINED);
}

void cancel_stream(XtGuiCapture *capture, uint32_t id) {
  CaptureStream *stream = stream_by_id(capture, id);
  if (stream == nullptr || stream->closed) return;
  stream->canceled = true;
  stream->pending = false;
  stream->controller = XT_UNDEFINED;
  /* A not-yet-submitted frame can be removed immediately. An in-flight job
   * stays until its GPU fence completes, where it is skipped rather than
   * written into the cancelled stream. */
  for (auto it = capture->pending.begin(); it != capture->pending.end();) {
    if (it->kind == JobKind::Stream && it->stream_id == id) it = capture->pending.erase(it);
    else ++it;
  }
  Deferred *pull = stream->pull;
  stream->pull = nullptr;
  xt_capture_settle(pull, false, XT_UNDEFINED);
}

void fail_jobs(std::vector<CaptureJob> &jobs, XtGuiCapture *capture, const char *message) {
  const xt_value error = xt_capture_error(message);
  for (CaptureJob &job : jobs) {
    if (job.kind == JobKind::Stream) {
      if (capture != nullptr) fail_stream(capture, job.stream_id, error);
    } else {
      xt_capture_settle(job.deferred, true, error);
    }
  }
  jobs.clear();
}

bool stream_job_due(XtGuiCapture *capture, const CaptureJob &job, double now) {
  CaptureStream *stream = stream_by_id(capture, job.stream_id);
  if (stream == nullptr || stream->canceled || stream->closed || !stream->pending) return false;
  return now >= stream->next_ms;
}

bool pending_job_live(XtGuiCapture *capture, const CaptureJob &job) {
  if (job.kind != JobKind::Stream) return true;
  CaptureStream *stream = stream_by_id(capture, job.stream_id);
  return stream != nullptr && !stream->canceled && !stream->closed && stream->pending;
}

xt_value array_buffer_from(const std::vector<unsigned char> &bytes) {
  xt_value buffer = xt_array_buffer_alloc((uint32_t)bytes.size());
  if (!bytes.empty()) {
    xt_array_buffer_copy_bytes_in(buffer, 0, bytes.data(), (uint32_t)bytes.size());
  }
  return buffer;
}

xt_value pixels_object(const std::vector<unsigned char> &pixels, int width, int height,
                       bool stream_fields, double timestamp, int sequence) {
  xt_value data = array_buffer_from(pixels);
  xt_value object = xt_object_new();
  xt_object_set(object, xt_capture_string("width"), xt_number((double)width));
  xt_object_set(object, xt_capture_string("height"), xt_number((double)height));
  xt_object_set(object, xt_capture_string("format"), xt_capture_string("rgba8"));
  xt_object_set(object, xt_capture_string("data"), data);
  if (stream_fields) {
    xt_object_set(object, xt_capture_string("timestamp"), xt_number(timestamp));
    xt_object_set(object, xt_capture_string("sequence"), xt_number((double)sequence));
  }
  return object;
}

/** Convert a supported swapchain colour target to tightly packed, top-down,
 * non-premultiplied RGBA8. */
bool format_to_rgba(SDL_GPUTextureFormat format, const unsigned char *source,
                    unsigned char *target, size_t pixel_count) {
  bool red_first = false;
  bool blue_first = false;
  switch (format) {
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM_SRGB:
      red_first = true;
      break;
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM:
    case SDL_GPU_TEXTUREFORMAT_B8G8R8A8_UNORM_SRGB:
      blue_first = true;
      break;
    default:
      return false;
  }
  for (size_t i = 0; i < pixel_count; i++) {
    const unsigned char *in = source + i * 4;
    const unsigned char red = red_first ? in[0] : in[2];
    const unsigned char green = in[1];
    const unsigned char blue = blue_first ? in[0] : in[2];
    const unsigned char alpha = in[3];
    unsigned char *out = target + i * 4;
    if (alpha == 0) {
      out[0] = 0;
      out[1] = 0;
      out[2] = 0;
    } else if (alpha == 255) {
      out[0] = red;
      out[1] = green;
      out[2] = blue;
    } else {
      out[0] = (unsigned char)(((unsigned)red * 255u + alpha / 2u) / alpha);
      out[1] = (unsigned char)(((unsigned)green * 255u + alpha / 2u) / alpha);
      out[2] = (unsigned char)(((unsigned)blue * 255u + alpha / 2u) / alpha);
    }
    out[3] = alpha;
  }
  return true;
}

void release_gpu(XtGuiCapture *capture) {
  if (g_device == nullptr) return;
  if (capture->fence != nullptr) {
    SDL_ReleaseGPUFence(g_device, capture->fence);
    capture->fence = nullptr;
  }
  if (capture->texture != nullptr) {
    SDL_ReleaseGPUTexture(g_device, capture->texture);
    capture->texture = nullptr;
  }
  if (capture->download != nullptr) {
    SDL_ReleaseGPUTransferBuffer(g_device, capture->download);
    capture->download = nullptr;
  }
  capture->texture_width = 0;
  capture->texture_height = 0;
  capture->texture_format = SDL_GPU_TEXTUREFORMAT_INVALID;
  capture->download_size = 0;
}

bool ensure_target(XtGuiCapture *capture, SDL_GPUTextureFormat format, int width, int height,
                   const char **failure) {
  if (!SDL_GPUTextureSupportsFormat(g_device, format, SDL_GPU_TEXTURETYPE_2D,
                                    SDL_GPU_TEXTUREUSAGE_COLOR_TARGET)) {
    *failure = "window capture: the window's render-target format cannot be used offscreen";
    return false;
  }
  if (capture->texture != nullptr &&
      (capture->texture_width != width || capture->texture_height != height ||
       capture->texture_format != format)) {
    SDL_ReleaseGPUTexture(g_device, capture->texture);
    capture->texture = nullptr;
  }
  if (capture->texture == nullptr) {
    SDL_GPUTextureCreateInfo info;
    memset(&info, 0, sizeof(info));
    info.type = SDL_GPU_TEXTURETYPE_2D;
    info.format = format;
    info.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
    info.width = (Uint32)width;
    info.height = (Uint32)height;
    info.layer_count_or_depth = 1;
    info.num_levels = 1;
    info.sample_count = SDL_GPU_SAMPLECOUNT_1;
    capture->texture = SDL_CreateGPUTexture(g_device, &info);
    if (capture->texture == nullptr) {
      *failure = "window capture: could not create the offscreen render target";
      return false;
    }
    capture->texture_width = width;
    capture->texture_height = height;
    capture->texture_format = format;
  }
  const uint32_t bytes = (uint32_t)((size_t)width * (size_t)height * 4);
  if (capture->download != nullptr && capture->download_size != bytes) {
    SDL_ReleaseGPUTransferBuffer(g_device, capture->download);
    capture->download = nullptr;
  }
  if (capture->download == nullptr) {
    SDL_GPUTransferBufferCreateInfo info;
    memset(&info, 0, sizeof(info));
    info.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
    info.size = bytes;
    capture->download = SDL_CreateGPUTransferBuffer(g_device, &info);
    if (capture->download == nullptr) {
      *failure = "window capture: could not create the pixel download buffer";
      return false;
    }
    capture->download_size = bytes;
  }
  return true;
}

void deliver_jobs(XtGuiCapture *capture, std::vector<CaptureJob> &jobs,
                  const std::vector<unsigned char> &pixels, int width, int height,
                  double timestamp) {
  bool need_png = false;
  for (const CaptureJob &job : jobs) {
    if (job.kind == JobKind::Png) need_png = true;
  }
  std::vector<unsigned char> png;
  if (need_png && !xtgui::encode_rgba8_png(pixels.data(), width, height, &png)) {
    fail_jobs(jobs, capture, "window capture: PNG encoding failed");
    return;
  }
  for (CaptureJob &job : jobs) {
    if (job.kind == JobKind::Png) {
      xt_capture_settle(job.deferred, false, array_buffer_from(png));
    } else if (job.kind == JobKind::Pixels) {
      xt_capture_settle(job.deferred, false,
                        pixels_object(pixels, width, height, false, 0.0, 0));
    } else {
      CaptureStream *stream = stream_by_id(capture, job.stream_id);
      if (stream == nullptr || stream->canceled || stream->closed || !stream->pending) {
        if (stream != nullptr && stream->pull != nullptr) {
          Deferred *pull = stream->pull;
          stream->pull = nullptr;
          xt_capture_settle(pull, false, XT_UNDEFINED);
        }
        continue;
      }
      const int sequence = ++stream->sequence;
      xt_value frame = pixels_object(pixels, width, height, true, timestamp, sequence);
      if (XT_IS_OBJECT(stream->controller)) {
        xt_call_method(stream->controller, xt_capture_string("enqueue"), 1, &frame);
      }
      stream->pending = false;
      stream->controller = XT_UNDEFINED;
      Deferred *pull = stream->pull;
      stream->pull = nullptr;
      xt_capture_settle(pull, false, XT_UNDEFINED);
    }
  }
  jobs.clear();
}

}  // namespace

int xt_gui_capture_wants_frame(XtGuiWindow *win) {
  if (win == nullptr || !win->open || win->capture == nullptr) return 0;
  XtGuiCapture *capture = win->capture;
  if (capture->reading) return 0;
  const double now = xt_monotonic_ms();
  for (const CaptureJob &job : capture->pending) {
    if (!pending_job_live(capture, job)) continue;
    if (job.kind != JobKind::Stream || stream_job_due(capture, job, now)) return 1;
  }
  return 0;
}

int xt_gui_capture_has_work(void) {
  for (int i = 0; i < g_window_count; i++) {
    XtGuiCapture *capture = g_windows[i].capture;
    if (capture == nullptr) continue;
    if (capture->reading) return 1;
    for (const CaptureJob &job : capture->pending) {
      if (pending_job_live(capture, job)) return 1;
    }
    for (const auto &stream : capture->streams) {
      if (stream->pull != nullptr) return 1;
    }
  }
  return 0;
}

void xt_gui_capture_poll(XtGuiWindow *win) {
  if (win == nullptr || win->capture == nullptr) return;
  XtGuiCapture *capture = win->capture;
  if (!capture->reading || capture->fence == nullptr || g_device == nullptr) return;
  if (!SDL_QueryGPUFence(g_device, capture->fence)) return;

  const int width = capture->width;
  const int height = capture->height;
  const SDL_GPUTextureFormat format = capture->texture_format;
  const double timestamp = capture->timestamp;
  std::vector<CaptureJob> jobs = std::move(capture->inflight);
  capture->inflight.clear();
  capture->reading = false;

  const unsigned char *mapped =
      (const unsigned char *)SDL_MapGPUTransferBuffer(g_device, capture->download, false);
  if (mapped == nullptr) {
    SDL_ReleaseGPUFence(g_device, capture->fence);
    capture->fence = nullptr;
    fail_jobs(jobs, capture, "window capture: could not read the downloaded pixels");
    return;
  }
  const size_t count = (size_t)width * (size_t)height;
  std::vector<unsigned char> pixels(count * 4);
  const bool converted = format_to_rgba(format, mapped, pixels.data(), count);
  SDL_UnmapGPUTransferBuffer(g_device, capture->download);
  SDL_ReleaseGPUFence(g_device, capture->fence);
  capture->fence = nullptr;
  if (!converted) {
    fail_jobs(jobs, capture, "window capture: unsupported render-target pixel format");
    return;
  }
  deliver_jobs(capture, jobs, pixels, width, height, timestamp);
}

void xt_gui_capture_poll_all(void) {
  for (int i = 0; i < g_window_count; i++) xt_gui_capture_poll(&g_windows[i]);
}

void xt_gui_capture_render_frame(XtGuiWindow *win, float viewport_width,
                                 float viewport_height, float pixel_density) {
  if (!xt_gui_capture_wants_frame(win)) return;
  XtGuiCapture *capture = win->capture;
  const double now = xt_monotonic_ms();
  std::vector<CaptureJob> jobs;
  std::deque<CaptureJob> keep;
  while (!capture->pending.empty()) {
    CaptureJob job = capture->pending.front();
    capture->pending.pop_front();
    if (!pending_job_live(capture, job)) continue;
    if (job.kind == JobKind::Stream) {
      CaptureStream *stream = stream_by_id(capture, job.stream_id);
      if (now < stream->next_ms) {
        keep.push_back(job);
        continue;
      }
      stream->next_ms = now + stream->interval_ms;
    }
    jobs.push_back(job);
  }
  capture->pending.swap(keep);
  if (jobs.empty()) return;

  const bool renderer_ready =
      win->window != NULL ? xt_gui_renderer_ensure(g_device, win->window)
                          : xt_gui_renderer_ensure_offscreen(g_device);
  if (!renderer_ready) {
    fail_jobs(jobs, capture, "window capture: the renderer is unavailable");
    return;
  }
  if (!(viewport_width > 0.0f) || !(viewport_height > 0.0f) || !(pixel_density > 0.0f)) {
    fail_jobs(jobs, capture, "window capture: the window has no drawable page area");
    return;
  }
  const double scaled_width = (double)viewport_width * (double)pixel_density;
  const double scaled_height = (double)viewport_height * (double)pixel_density;
  if (!(scaled_width >= 1.0) || !(scaled_height >= 1.0) || scaled_width > 16384.0 ||
      scaled_height > 16384.0) {
    fail_jobs(jobs, capture, "window capture: the window's pixel dimensions are unsupported");
    return;
  }
  const int width = (int)(scaled_width + 0.5);
  const int height = (int)(scaled_height + 0.5);
  const SDL_GPUTextureFormat format = xt_gui_renderer_target_format();
  if (!format_to_rgba(format, nullptr, nullptr, 0)) {
    fail_jobs(jobs, capture, "window capture: the window's render-target format is not supported");
    return;
  }
  const char *failure = "window capture: could not allocate capture resources";
  if (!ensure_target(capture, format, width, height, &failure)) {
    fail_jobs(jobs, capture, failure);
    return;
  }
  SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g_device);
  if (cmd == nullptr) {
    fail_jobs(jobs, capture, "window capture: could not acquire a GPU command buffer");
    return;
  }
  xt_gui_renderer_draw(cmd, capture->texture, win->background, &win->geometry,
                       &win->text_geometry, &win->image_geometry, win->display_list,
                       viewport_width, viewport_height, pixel_density);
  SDL_GPUTextureRegion region;
  memset(&region, 0, sizeof(region));
  region.texture = capture->texture;
  region.w = (Uint32)width;
  region.h = (Uint32)height;
  region.d = 1;
  SDL_GPUTextureTransferInfo destination;
  memset(&destination, 0, sizeof(destination));
  destination.transfer_buffer = capture->download;
  destination.pixels_per_row = (Uint32)width;
  destination.rows_per_layer = (Uint32)height;
  SDL_GPUCopyPass *copy = SDL_BeginGPUCopyPass(cmd);
  if (copy == nullptr) {
    SDL_CancelGPUCommandBuffer(cmd);
    fail_jobs(jobs, capture, "window capture: could not copy the frame for download");
    return;
  }
  SDL_DownloadFromGPUTexture(copy, &region, &destination);
  SDL_EndGPUCopyPass(copy);
  SDL_GPUFence *fence = SDL_SubmitGPUCommandBufferAndAcquireFence(cmd);
  if (fence == nullptr) {
    fail_jobs(jobs, capture, "window capture: could not start the pixel download");
    return;
  }
  capture->inflight = std::move(jobs);
  capture->fence = fence;
  capture->reading = true;
  capture->width = width;
  capture->height = height;
  capture->timestamp = now;
}

void xt_gui_capture_pump_others(XtGuiWindow *skip) {
  for (int i = 0; i < g_window_count; i++) {
    XtGuiWindow *win = &g_windows[i];
    if (win == skip || !win->open) continue;
    if (xt_gui_capture_wants_frame(win)) xt_gui_render_window(win);
  }
}

void xt_gui_capture_gc_scan(void) {
  for (const auto &entry : g_deferreds) {
    xt_gc_mark_value(entry.second->resolve);
    xt_gc_mark_value(entry.second->reject);
  }
  for (int i = 0; i < g_window_count; i++) {
    XtGuiCapture *capture = g_windows[i].capture;
    if (capture == nullptr) continue;
    for (const auto &stream : capture->streams) xt_gc_mark_value(stream->controller);
  }
}

void xt_gui_capture_shutdown(XtGuiWindow *win) {
  if (win == nullptr || win->capture == nullptr) return;
  XtGuiCapture *capture = win->capture;
  const xt_value error = xt_capture_error("window capture: the window was closed");
  for (const auto &stream : capture->streams) {
    fail_stream(capture, stream->id, error);
  }
  for (CaptureJob &job : capture->pending) {
    if (job.kind == JobKind::Stream) fail_stream(capture, job.stream_id, error);
    else xt_capture_settle(job.deferred, true, error);
  }
  capture->pending.clear();
  for (CaptureJob &job : capture->inflight) {
    if (job.kind == JobKind::Stream) fail_stream(capture, job.stream_id, error);
    else xt_capture_settle(job.deferred, true, error);
  }
  capture->inflight.clear();
  if (capture->reading && capture->fence != nullptr && g_device != nullptr) {
    SDL_WaitForGPUFences(g_device, true, &capture->fence, 1);
    capture->reading = false;
  }
  if (capture->fence != nullptr && g_device != nullptr) {
    SDL_ReleaseGPUFence(g_device, capture->fence);
    capture->fence = nullptr;
  }
  release_gpu(capture);
  capture->streams.clear();
  win->capture = nullptr;
  delete capture;
}

namespace {

xt_value capture_promise(XtGuiWindow *win, JobKind kind) {
  if (win == nullptr || !win->open || (win->window == nullptr && !win->headless) ||
      g_device == nullptr) {
    return xt_promise_reject(xt_capture_error("window capture: the window is not open"));
  }
  Deferred *deferred = nullptr;
  xt_value promise = xt_capture_new_deferred(&deferred);
  CaptureJob job;
  job.kind = kind;
  job.deferred = deferred;
  capture_for(win).pending.push_back(job);
  xt_browser_schedule_frame();
  return promise;
}

}  // namespace

xt_value xt_gui_window_capture(xt_value self, xt_value env, int32_t argc, xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  return capture_promise(xt_gui_window_from_this(self), JobKind::Png);
}

xt_value xt_gui_window_capture_pixels(xt_value self, xt_value env, int32_t argc,
                                      xt_value *argv) {
  (void)env;
  (void)argc;
  (void)argv;
  return capture_promise(xt_gui_window_from_this(self), JobKind::Pixels);
}

XtGuiCapture *xt_capture_for_window(XtGuiWindow *win) { return &capture_for(win); }

CaptureStream *xt_capture_stream_by_id(XtGuiCapture *capture, uint32_t id) {
  return stream_by_id(capture, id);
}

void xt_capture_fail_stream(XtGuiCapture *capture, uint32_t id, xt_value error) {
  fail_stream(capture, id, error);
}

void xt_capture_cancel_stream(XtGuiCapture *capture, uint32_t id) {
  cancel_stream(capture, id);
}
