/*
 * xbintsc GUI engine — RGBA8 PNG output shared by canvases and window
 * captures.
 */
#ifndef XT_GUI_PNG_ENCODE_H
#define XT_GUI_PNG_ENCODE_H

#include <vector>

namespace xtgui {

/** Encode tightly packed, top-down RGBA8 pixels as a PNG. Uses stored deflate
 * blocks so the engine does not need a compression dependency. */
bool encode_rgba8_png(const unsigned char *pixels, int width, int height,
                      std::vector<unsigned char> *out);

}  // namespace xtgui

#endif /* XT_GUI_PNG_ENCODE_H */
