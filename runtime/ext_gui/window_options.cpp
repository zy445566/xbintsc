#include "window_options.h"

namespace {

const char *string_or(xt_value value, const char *fallback) {
  return XT_IS_STRING(value) ? xt_string_data(value) : fallback;
}

int int_or(xt_value value, int fallback) {
  return XT_IS_NUMBER(value) ? (int)xt_to_number(value) : fallback;
}

}  // namespace

bool xt_gui_parse_window_options(int32_t argc, xt_value *argv,
                                 XtGuiWindowOptions *out) {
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
    xt_value headless_value = xt_object_get_cstr(options, "headless");
    if (!XT_IS_UNDEFINED(headless_value)) {
      if (!XT_IS_BOOL(headless_value)) {
        out->error = "xbintsc gui: createWindow option headless must be a boolean";
        return false;
      }
      out->headless = xt_truthy(headless_value) != 0;
    }
    xt_value ratio = xt_object_get_cstr(options, "pixelRatio");
    if (!XT_IS_UNDEFINED(ratio)) {
      if (!XT_IS_NUMBER(ratio)) {
        out->error = "xbintsc gui: createWindow option pixelRatio must be a number";
        return false;
      }
      out->has_pixel_ratio = true;
      out->pixel_ratio = (float)xt_to_number(ratio);
    }
    out->title = string_or(xt_object_get_cstr(options, "title"), out->title);
    out->width = int_or(xt_object_get_cstr(options, "width"), out->width);
    out->height = int_or(xt_object_get_cstr(options, "height"), out->height);
    xt_value density = xt_object_get_cstr(options, "highDensity");
    if (!XT_IS_UNDEFINED(density)) out->high_density = xt_truthy(density);
    if (!option_bool(options, "resizable", true)) out->flags &= ~SDL_WINDOW_RESIZABLE;
    if (option_bool(options, "borderless", false)) out->flags |= SDL_WINDOW_BORDERLESS;
    if (option_bool(options, "alwaysOnTop", false)) out->flags |= SDL_WINDOW_ALWAYS_ON_TOP;
    if (option_bool(options, "hidden", false)) out->flags |= SDL_WINDOW_HIDDEN;
    if (option_bool(options, "fullscreen", false)) out->flags |= SDL_WINDOW_FULLSCREEN;
    out->x = (int)option_number(options, "x", &out->has_x, 0);
    out->y = (int)option_number(options, "y", &out->has_y, 0);
    out->opacity = (float)option_number(options, "opacity", &out->has_opacity, 1.0);
    out->maximized = option_bool(options, "maximized", false);
    out->minimized = option_bool(options, "minimized", false);
  } else if (XT_IS_STRING(options)) {
    out->title = xt_string_data(options);
    out->width = int_or(xt_arg(argc, argv, 1), out->width);
    out->height = int_or(xt_arg(argc, argv, 2), out->height);
  }

  if (out->headless) {
    if (!(out->pixel_ratio > 0.0f) || !(out->pixel_ratio == out->pixel_ratio) ||
        out->pixel_ratio > 16.0f) {
      out->error =
          "xbintsc gui: createWindow pixelRatio must be a finite number in (0, 16]";
      return false;
    }
    if (option_bool(options, "hidden", false)) {
      out->error =
          "xbintsc gui: createWindow hidden and headless cannot both be enabled: hidden asks "
          "for a native window, headless asks for none";
      return false;
    }
    static const char *const presentation_options[] = {
        "resizable", "borderless", "alwaysOnTop", "fullscreen", "x",
        "y",         "opacity",   "maximized",   "minimized",
    };
    if (XT_IS_OBJECT(options)) {
      for (const char *name : presentation_options) {
        if (!XT_IS_UNDEFINED(xt_object_get_cstr(options, name))) {
          out->error = std::string("xbintsc gui: createWindow option ") + name +
                       " requires a native window and is not available with headless";
          return false;
        }
      }
    }
  } else if (out->has_pixel_ratio) {
    out->error = "xbintsc gui: createWindow pixelRatio is only supported with headless";
    return false;
  }
  return true;
}
