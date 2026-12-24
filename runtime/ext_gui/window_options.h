#ifndef XT_GUI_WINDOW_OPTIONS_H
#define XT_GUI_WINDOW_OPTIONS_H

#include "gui_engine.h"

#include <string>

/** Parsed `createWindow` arguments, including options that only make sense for
 * a native window. */
struct XtGuiWindowOptions {
  const char *title = "xbintsc gui";
  int width = 800;
  int height = 600;
  bool high_density = true;
  bool headless = false;
  bool has_pixel_ratio = false;
  float pixel_ratio = 1.0f;
  SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE;
  bool has_x = false;
  bool has_y = false;
  int x = 0;
  int y = 0;
  bool has_opacity = false;
  float opacity = 1.0f;
  bool maximized = false;
  bool minimized = false;
  std::string error;
};

/** Parse and validate the object/legacy string arguments. A false return leaves
 * a user-facing reason in `options->error`. */
bool xt_gui_parse_window_options(int32_t argc, xt_value *argv,
                                 XtGuiWindowOptions *options);

#endif /* XT_GUI_WINDOW_OPTIONS_H */
