/*
 * xbintsc GUI engine — input dispatch (pointer/wheel/key), pointer hover
 * tracking and the per-frame rendering of every open window.
 */

#include "gui_internal.h"
#include "gui_keymap.h"
#include "listener_options.h"

#include "form_state.h"
#include "paint.h"
#include "perf.h"

#include <algorithm>
#include <stdio.h>
#include <string.h>

#include <string>

using namespace guidev;

void xt_gui_flush_dom(XtGuiWindow *win) {
  if (win == NULL || win->document == nullptr) return;
  bool mutated = win->struct_dirty != 0;
  win->struct_dirty = 0;
  if (win->document->takeDirty()) mutated = true;
  if (!mutated) return;
  float width = 0;
  float height = 0;
  xt_gui_window_viewport(win, &width, &height);
  win->document->restyle(width, height);
  win->geometry.dirty = 1;
  win->present_dirty = 1;
}

/* -- page scroll ---------------------------------------------------------- */

namespace {

void content_bounds(const xtgui::LayoutBox *box, float *max_x, float *max_y) {
  if (box == nullptr) return;
  float right = box->x + box->width;
  float bottom = box->y + box->height;
  if (right > *max_x) *max_x = right;
  if (bottom > *max_y) *max_y = bottom;
  for (const std::unique_ptr<xtgui::LayoutBox> &child : box->children) {
    content_bounds(child.get(), max_x, max_y);
  }
}

}  // namespace

void xt_gui_scroll_bounds(XtGuiWindow *win, float *max_x, float *max_y) {
  float content_x = 0;
  float content_y = 0;
  if (win != nullptr && win->document != nullptr) {
    xt_gui_flush_dom(win);
    content_bounds(win->document->layout().root(), &content_x, &content_y);
  }
  float viewport_width = 0;
  float viewport_height = 0;
  if (win != nullptr) xt_gui_window_viewport(win, &viewport_width, &viewport_height);
  *max_x = content_x > viewport_width ? content_x - viewport_width : 0.0f;
  *max_y = content_y > viewport_height ? content_y - viewport_height : 0.0f;
}

void xt_gui_scroll_to(XtGuiWindow *win, float x, float y) {
  if (win == nullptr) return;
  float max_x = 0;
  float max_y = 0;
  xt_gui_scroll_bounds(win, &max_x, &max_y);
  if (x < 0.0f) x = 0.0f;
  if (y < 0.0f) y = 0.0f;
  if (x > max_x) x = max_x;
  if (y > max_y) y = max_y;
  if (x == win->scroll_x && y == win->scroll_y) return;
  win->scroll_x = x;
  win->scroll_y = y;
  win->geometry.dirty = 1;
  win->present_dirty = 1;
  xt_gui_emit(win, "scroll");
}

/* -- input events --------------------------------------------------------- */

/** Deepest element under (x, y), or NULL. */
static const xtgui::Node *xt_gui_hit_node(XtGuiWindow *win, float x, float y) {
  if (win->document == nullptr) return nullptr;
  const xtgui::LayoutBox *box =
      win->document->layout().hitTest(x + win->scroll_x, y + win->scroll_y);
  const xtgui::Node *node = box != nullptr ? box->node : nullptr;
  while (node != nullptr && !node->isElement()) node = node->parent;
  return node;
}

/** Deepest element under (x, y) as a CSS-like descriptor, or an empty string. */
std::string xt_gui_hit_test(XtGuiWindow *win, float x, float y) {
  const xtgui::Node *node = xt_gui_hit_node(win, x, y);
  return node == nullptr ? std::string() : xtgui::xt_dom_describe(node);
}

/** Update the hovered element from an already resolved target node; marks paint
 * dirty when the hover state (and therefore the styles) changed. */
static void xt_gui_update_hover(XtGuiWindow *win, const xtgui::Node *node) {
  if (win->document == nullptr) return;
  if (win->document->setHover(node)) {
    win->geometry.dirty = 1;
    win->present_dirty = 1;
  }
  guidev::applyCursor(win, node);
}

/** Pointer payload. `node` is the hit-test result the caller already resolved,
 * so one event does not walk the layout tree three times. `movement_x`/
 * `movement_y` are the raw deltas (`movementX`/`movementY`): zero for button
 * events, SDL's `xrel`/`yrel` for motion. */
static xt_value xt_gui_pointer_payload(const char *type, XtGuiWindow *win, float x, float y,
                                       int button, int clicks, const xtgui::Node *node,
                                       float movement_x, float movement_y) {
  (void)win;
  xt_value payload = xt_object_new();
  xt_object_set(payload, xt_string_from_cstr("type"), xt_string_from_cstr(type));
  xt_object_set(payload, xt_string_from_cstr("x"), xt_number(x));
  xt_object_set(payload, xt_string_from_cstr("y"), xt_number(y));
  xt_object_set(payload, xt_string_from_cstr("clientX"), xt_number(x));
  xt_object_set(payload, xt_string_from_cstr("clientY"), xt_number(y));
  xt_object_set(payload, xt_string_from_cstr("movementX"), xt_number(movement_x));
  xt_object_set(payload, xt_string_from_cstr("movementY"), xt_number(movement_y));
  xt_object_set(payload, xt_string_from_cstr("button"), xt_number(button));
  xt_object_set(payload, xt_string_from_cstr("clicks"), xt_number(clicks));
  if (node != nullptr) {
    std::string target = xtgui::xt_dom_describe(node);
    if (!target.empty()) {
      xt_object_set(payload, xt_string_from_cstr("target"),
                    xt_string_from_cstr(target.c_str()));
    }
  }
  return payload;
}

void xt_gui_dispatch_pointer(XtGuiWindow *win, const char *type, float x, float y, int button,
                             int clicks, float movement_x, float movement_y) {
  if (win == NULL || !win->open) return;
  /* While the pointer is locked every pointer event targets the locked element
   * and the cursor no longer hits new elements: the only thing that moves is
   * the raw delta. Hovering is frozen too, so the page does not restyle under a
   * hidden cursor. */
  const bool locked = win->pointer_lock_node != nullptr;
  const xtgui::Node *node = locked ? win->pointer_lock_node : xt_gui_hit_node(win, x, y);
  xtgui::Node *target = const_cast<xtgui::Node *>(node);
  if (!locked) xt_gui_update_hover(win, node);
  bool prevented = false;
  if (win->document != nullptr) {
    if (strcmp(type, "mousedown") == 0) {
      if (target != nullptr && xtgui::xt_form_is_focusable(target)) {
        xt_gui_form_pointer(win, "mousedown", target, x, y);
      } else if (target != nullptr && xtgui::xt_form_is_control(target)) {
        /* A disabled/hidden control is not focusable and does not take focus. */
        xt_gui_set_focus(win, nullptr);
      } else {
        xt_gui_set_focus(win, target);
      }
      if (win->document->setActive(node)) {
        win->geometry.dirty = 1;
        win->present_dirty = 1;
      }
    } else if (strcmp(type, "mouseup") == 0) {
      const xtgui::Node *active = win->document->active();
      if (active != nullptr && active->form && active->form->dragging) {
        xt_gui_form_pointer(win, "mouseup", const_cast<xtgui::Node *>(active), x, y);
      }
      if (win->document->setActive(nullptr)) {
        win->geometry.dirty = 1;
        win->present_dirty = 1;
      }
    } else if (strcmp(type, "mousemove") == 0) {
      const xtgui::Node *active = win->document->active();
      if (active != nullptr && active->form && active->form->dragging) {
        xt_gui_form_pointer(win, "mousemove", const_cast<xtgui::Node *>(active), x, y);
      }
    }
  }
  xt_value payload = xt_gui_pointer_payload(type, win, x, y, button, clicks, node, movement_x,
                                             movement_y);
  if (node != nullptr) prevented = xt_gui_emit_dom_event(win, type, node, payload);
  xt_gui_emit_payload(win, type, payload);
  if (!prevented && node != nullptr && strcmp(type, "click") == 0) {
    xt_gui_form_pointer(win, "click", target, x, y);
  }
}

void xt_gui_dispatch_wheel(XtGuiWindow *win, float x, float y, float delta_x, float delta_y) {
  if (win == NULL || !win->open) return;
  const xtgui::Node *node = xt_gui_hit_node(win, x, y);
  xt_value payload = xt_gui_pointer_payload("wheel", win, x, y, -1, 0, node, 0.0f, 0.0f);
  xt_object_set(payload, xt_string_from_cstr("deltaX"), xt_number(delta_x));
  xt_object_set(payload, xt_string_from_cstr("deltaY"), xt_number(delta_y));
  if (node != nullptr) xt_gui_emit_dom_event(win, "wheel", node, payload);
  xt_gui_emit_payload(win, "wheel", payload);
  /* Default action: scroll the page (content that fits does not move). */
  xt_gui_scroll_to(win, win->scroll_x + delta_x, win->scroll_y + delta_y);
}

static xt_value xt_gui_key_payload(const char *type, const char *key, const char *code, bool repeat,
                                   bool ctrl, bool shift, bool alt, bool meta) {
  xt_value payload = xt_object_new();
  xt_object_set(payload, xt_string_from_cstr("type"), xt_string_from_cstr(type));
  xt_object_set(payload, xt_string_from_cstr("key"), xt_string_from_cstr(key));
  xt_object_set(payload, xt_string_from_cstr("code"), xt_string_from_cstr(code));
  xt_object_set(payload, xt_string_from_cstr("repeat"), repeat ? XT_TRUE : XT_FALSE);
  /* Legacy DOM fields and their current `*Key` spellings: a page may read
   * either, and WheelEvent/MouseEvent already expose both where they apply. */
  xt_object_set(payload, xt_string_from_cstr("ctrl"), ctrl ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("shift"), shift ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("alt"), alt ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("meta"), meta ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("ctrlKey"), ctrl ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("shiftKey"), shift ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("altKey"), alt ? XT_TRUE : XT_FALSE);
  xt_object_set(payload, xt_string_from_cstr("metaKey"), meta ? XT_TRUE : XT_FALSE);
  return payload;
}

static const xtgui::Node *xt_gui_find_body(const xtgui::Node *node) {
  if (node == nullptr) return nullptr;
  if (node->isElement() && node->tag == "body") return node;
  for (const std::unique_ptr<xtgui::Node> &child : node->children) {
    if (const xtgui::Node *found = xt_gui_find_body(child.get())) return found;
  }
  return nullptr;
}

/** The element a keyboard event targets when nothing is focused: `<body>`,
 * like a browser, or the document root for a page without one. */
static const xtgui::Node *xt_gui_key_target(XtGuiWindow *win) {
  if (win->document == nullptr) return nullptr;
  if (const xtgui::Node *focused = win->document->focus()) return focused;
  const xtgui::Node *root = win->document->root();
  if (const xtgui::Node *body = xt_gui_find_body(root)) return body;
  return root;
}

/** Deliver one fully built keyboard payload to the DOM (bubbling from the
 * focused element / body to `document`) and then to `window` listeners. When
 * the DOM did not cancel a `keydown`, run the focused control's editing
 * default action. */
static void xt_gui_dispatch_key_payload(XtGuiWindow *win, const char *type, xt_value payload) {
  if (win == NULL || !win->open) return;
  const xtgui::Node *node = xt_gui_key_target(win);
  bool prevented = false;
  if (node != nullptr) prevented = xt_gui_emit_dom_event(win, type, node, payload);
  xt_gui_emit_payload(win, type, payload);
  if (!prevented && strcmp(type, "keydown") == 0) {
    xt_gui_form_key_down(win, payload);
    /* Tab is the one editing command that works from any element, not only a
     * focused text field: move focus along the tabbable order. */
    xt_value key = xt_object_get_cstr(payload, "key");
    if (XT_IS_STRING(key) && strcmp(xt_string_data(key), "Tab") == 0) {
      bool shift = xt_truthy(xt_object_get_cstr(payload, "shiftKey")) ||
                   xt_truthy(xt_object_get_cstr(payload, "shift"));
      xt_gui_focus_step(win, !shift);
    }
  }
}

void xt_gui_dispatch_key(XtGuiWindow *win, const char *type, const char *key, const char *code) {
  xt_value payload = xt_gui_key_payload(type, key, code, false, false, false, false, false);
  xt_gui_dispatch_key_payload(win, type, payload);
}

void xt_gui_dispatch_key_with_modifiers(XtGuiWindow *win, const char *type, const char *key,
                                        const char *code, bool repeat, bool ctrl, bool shift,
                                        bool alt, bool meta) {
  xt_value payload = xt_gui_key_payload(type, key, code, repeat, ctrl, shift, alt, meta);
  xt_gui_dispatch_key_payload(win, type, payload);
}

void xt_gui_dispatch_physical_key(XtGuiWindow *win, const char *type, int scancode, int keycode,
                                  bool repeat, bool ctrl, bool shift, bool alt, bool meta,
                                  bool caps_lock) {
  std::string key;
  std::string code;
  xt_gui_key_names(static_cast<SDL_Scancode>(scancode), static_cast<SDL_Keycode>(keycode), shift,
                   caps_lock, &key, &code);
  xt_value payload = xt_gui_key_payload(type, key.c_str(), code.c_str(), repeat, ctrl, shift, alt,
                                        meta);
  /* Mark the payload so the editing default action knows the produced text will
   * arrive separately as `SDL_EVENT_TEXT_INPUT` (inserting the US `key` here too
   * would double every character on an IME or non-US layout). */
  xt_object_set(payload, xt_string_from_cstr("__xt_gui_physical"), XT_TRUE);
  xt_gui_dispatch_key_payload(win, type, payload);
}

/* -- rendering ------------------------------------------------------------ */

void xt_gui_run_animation_frames(XtGuiWindow *win, double timestamp_ms) {
  if (win == NULL || win->animation_frames.empty()) return;
  /* Swap the queue into a member, not a local: the GC root provider marks
   * `running_frames` too, so a collection triggered while one callback runs
   * cannot free the rest of the batch. Re-queueing from a callback lands in
   * `animation_frames` and runs on the *next* frame, not this one. */
  std::vector<XtGuiAnimationFrame> &frames = win->running_frames;
  frames.swap(win->animation_frames);
  for (const XtGuiAnimationFrame &frame : frames) {
    if (!win->open) break;
    xt_value arg = xt_number(timestamp_ms);
    xt_gui_invoke(frame.fn, win->object, 1, &arg);
  }
  frames.clear();
}

void xt_gui_render_window(XtGuiWindow *win) {
  if (win == NULL || !win->open || (win->window == NULL && !win->headless) || g_device == NULL)
    return;
  /* A finished download releases the one offscreen target before this frame
   * decides whether another capture may be rendered into it. */
  xt_gui_capture_poll(win);
  xtgui::xt_perf_frame_begin();
  /* The events were dispatched before the frame began. A redraw the window
   * system asked for is charged to `exposes` once this frame actually presents
   * (several expose events coalesce into one present); the flag is consumed
   * here because only this frame may claim it. */
  bool window_requested = win->expose_pending != 0;
  win->expose_pending = 0;
  float viewport_width = 0;
  float viewport_height = 0;
  xt_gui_window_viewport(win, &viewport_width, &viewport_height);

  /* Drive CSS transitions. */
  double now = (double)SDL_GetTicks();
  double delta = win->last_frame_ms > 0.0 ? now - win->last_frame_ms : 0.0;
  win->last_frame_ms = now;
  /* Animation-frame callbacks run before layout, so any DOM mutation they make
   * is picked up by this same frame. A page that asked for a frame expects it
   * to be presented even when its callback changed nothing visible. */
  if (!win->animation_frames.empty()) win->present_dirty = 1;
  /* The timestamp is a DOMHighResTimeStamp: the same clock as
   * `performance.now()`, not SDL's machine-uptime tick. This is the page's own
   * code (AOT-compiled `<script>`/rAF callbacks, including any WebGL command
   * recording it does), so it gets its own phase: without it a script-heavy
   * frame looked like unexplained time in `frame`. */
  {
    xtgui::PerfScope scope(&xtgui::g_perf_frame_ms.script);
    xt_gui_run_animation_frames(win, xt_monotonic_ms());
  }
  /* A callback may have closed the window (directly or through the
   * auto-close guard): `xt_gui_quit_window` released the document and the GPU
   * geometry, so there is nothing left to lay out or paint. */
  if (!win->open) {
    xtgui::xt_perf_frame_end();
    return;
  }
  /* Reconcile the decoder/canvas tables with the live DOM only when the
   * document changed (or on the first frame): walking the whole tree every
   * frame was a per-frame cost proportional to the element count even when a
   * page had no `<video>` or `<canvas>` at all. */
  bool dom_changed = win->struct_dirty != 0 || win->sync_dirty != 0 || !win->ready ||
                     (win->document != nullptr && win->document->dirty());
  if (dom_changed) {
    xt_gui_media_sync(win);
    xt_gui_canvas_sync(win);
    win->sync_dirty = 0;
  }
  /* Playback advances every frame (it raises the media DOM events), but only a
   * decoder that produced a frame asks to present. */
  xt_gui_media_tick(win, now);
  if (win->document != nullptr && win->document->advance(delta)) {
    win->geometry.dirty = 1;
    win->present_dirty = 1;
    xtgui::g_perf_frame.transitionFrames += 1;
  }

  /* A DOM mutation from a handler invalidates the tree: restyle/relayout
   * before (re)building the geometry. */
  {
    xtgui::PerfScope scope(&xtgui::g_perf_frame_ms.restyle);
    xt_gui_flush_dom(win);
  }

  /* Rebuild the geometry only when the document or viewport changed. */
  bool can_paint = win->window != NULL ? xt_gui_renderer_ensure(g_device, win->window)
                                       : xt_gui_renderer_ensure_offscreen(g_device);
  /* One command buffer for every upload this frame — geometry, glyph atlas,
   * image textures, video frames and canvas bitmaps — so K animated canvases
   * cost one submit, not K. */
  XtGuiUploadBatch uploads;
  xt_gui_upload_begin(&uploads, g_device);
  if (can_paint && win->geometry.dirty && win->document != nullptr) {
    {
      xtgui::PerfScope scope(&xtgui::g_perf_frame_ms.paint);
      /* Reuse the window's list: `clear()` keeps the payload vectors' capacity,
       * so a repaint does not reallocate every array from zero. */
      xtgui::DisplayList &list = win->display_list;
      list.clear();
      xtgui::xt_paint_build(win->document->layout().root(), list, viewport_width, viewport_height);
      xt_paint_translate(list, -win->scroll_x, -win->scroll_y);
      xtgui::g_perf_frame.paints += 1;
      xtgui::g_perf_frame.paintOps += (uint64_t)list.ops.size();
      {
        xtgui::PerfScope upload_scope(&xtgui::g_perf_frame_ms.upload);
        xt_gui_geometry_upload(g_device, &win->geometry, list, &uploads);
        float text_scale = xt_gui_window_pixel_density(win);
        xt_gui_text_upload(g_device, &win->text_geometry, list, text_scale, &uploads);
        xt_gui_image_upload(g_device, &win->image_geometry, list, text_scale, &uploads);
        xt_gui_build_runs(&win->geometry, &win->text_geometry, &win->image_geometry, list);
      }
      xtgui::g_perf_frame.drawRuns += (uint64_t)win->geometry.runs.size();
    }
    win->geometry.dirty = 0;
  }

  /* Upload any new video frame before the render command buffer is recorded,
   * so the draw samples the frame that just arrived. */
  bool uploaded = xt_gui_media_upload_frames(g_device, &uploads);
  /* Canvases are CPU-drawn: push any new bitmap without a relayout. */
  if (xt_gui_canvas_upload_frames(g_device, &uploads)) uploaded = true;
  xt_gui_upload_end(&uploads);
  /* WebGL contexts record into their own command buffers; submit them first so
   * the page's render pass samples this frame's drawing-buffer contents. */
  const XtWebglApi *webgl = xt_webgl_api();
  const bool webgl_live = webgl != nullptr && webgl->submit_all();
  if (uploaded || webgl_live) win->present_dirty = 1;

  /* No swapchain is needed for this pass: hidden, minimized and occluded
   * windows all get the same displayed page into the capture target. */
  {
    float density = xt_gui_window_pixel_density(win);
    xt_gui_capture_render_frame(win, viewport_width, viewport_height, density);
  }

  /* Present only when something happened. A static document otherwise burned a
   * swapchain acquire and a full-scene draw every frame. `XT_GUI_ALWAYS_PRESENT`
   * forces the old behaviour for debugging a missed invalidation. */
  static int always_present = -1;
  if (always_present < 0) {
    const char *value = SDL_getenv("XT_GUI_ALWAYS_PRESENT");
    always_present = (value != nullptr && value[0] != '\0' && strcmp(value, "0") != 0) ? 1 : 0;
  }
  const bool capture_wanted = xt_gui_capture_wants_frame(win) != 0;
  if (win->ready && win->present_dirty == 0 && always_present == 0 && !capture_wanted) {
    xtgui::g_perf_frame.skippedFrames += 1;
    xtgui::xt_perf_frame_end();
    return;
  }
  win->present_dirty = 0;

  if (win->headless) {
    /* A headless frame has no present target. Its prepared scene is enough to
     * make the page ready; an explicit capture renders the same scene above. */
    if (!win->ready) {
      win->ready = 1;
      xt_gui_emit(win, "ready");
    }
    xtgui::xt_perf_frame_end();
    return;
  }

  bool firstFrame = false;
  {
    /* Scoped: the timing must be recorded before `xt_perf_frame_end` copies
     * the frame's phase timings. */
    xtgui::PerfScope draw_scope(&xtgui::g_perf_frame_ms.draw);
    SDL_GPUCommandBuffer *cmd = SDL_AcquireGPUCommandBuffer(g_device);
    if (cmd != NULL) {
      SDL_GPUTexture *swapchain = NULL;
      SDL_ClearError();
      SDL_AcquireGPUSwapchainTexture(cmd, win->window, &swapchain, NULL, NULL);
      if (swapchain != NULL) {
        /* Attribute the present: a redraw the window system asked for, one a
         * starved frame had to defer, or this frame's own work. Both foreign
         * kinds carry work that was *not* done in this frame. */
        if (window_requested) {
          xtgui::g_perf_frame.exposes += 1;
        } else if (win->present_deferred != 0) {
          xtgui::g_perf_frame.deferred += 1;
        }
        win->present_deferred = 0;
        xtgui::g_perf_frame.presents += 1;
        if (can_paint) {
          float density = xt_gui_window_pixel_density(win);
          xt_gui_renderer_draw(cmd, swapchain, win->background, &win->geometry,
                               &win->text_geometry, &win->image_geometry,
                               win->display_list, viewport_width, viewport_height, density);
        } else {
          /* No renderer (no usable shader backend): still clear the window. */
          SDL_GPUColorTargetInfo target;
          memset(&target, 0, sizeof(target));
          target.texture = swapchain;
          target.clear_color.r = win->background[0];
          target.clear_color.g = win->background[1];
          target.clear_color.b = win->background[2];
          target.clear_color.a = win->background[3];
          target.load_op = SDL_GPU_LOADOP_CLEAR;
          target.store_op = SDL_GPU_STOREOP_STORE;
          SDL_GPURenderPass *pass = SDL_BeginGPURenderPass(cmd, &target, 1, NULL);
          if (pass != NULL) SDL_EndGPURenderPass(pass);
        }
        firstFrame = !win->ready;
        win->ready = 1;
      } else {
        /* No image this frame: SDL's non-blocking acquire skips when the GPU
         * still holds it or the window is hidden. Keep the invalidation pending
         * so the retained paint/upload work presents on the next frame. */
        static int acquire_failure_reported = 0;
        if (!acquire_failure_reported) {
          const char *why = SDL_GetError();
          fprintf(stderr, "xt_gui: swapchain acquire returned no image%s%s\n",
                  why != NULL && why[0] != '\0' ? ": " : " (starved)", why ? why : "");
        }        acquire_failure_reported = 1;
        win->present_dirty = 1;
        win->present_deferred = 1;
        xtgui::g_perf_frame.starvedFrames += 1;
      }
      SDL_SubmitGPUCommandBuffer(cmd);
    } else {
      /* No command buffer from the device: same treatment as a starved frame —
       * keep the invalidation so the page is shown once the device recovers. */
      win->present_dirty = 1;
      win->present_deferred = 1;
      xtgui::g_perf_frame.starvedFrames += 1;
    }
  }
  /* The first presented frame marks the window ready. Emitting after the
   * submit lets a `ready` handler safely close/destroy the window. */
  if (firstFrame) xt_gui_emit(win, "ready");
  /* A hidden window never gets a swapchain image to present. Its page is
   * nevertheless composed and can now be captured, so waiting for `ready`
   * must not deadlock the one program that uses it without showing a window. */
  if (!win->ready && win->window != NULL &&
      (SDL_GetWindowFlags(win->window) & SDL_WINDOW_HIDDEN) != 0) {
    win->ready = 1;
    xt_gui_emit(win, "ready");
  }
  xtgui::xt_perf_frame_end();
}
