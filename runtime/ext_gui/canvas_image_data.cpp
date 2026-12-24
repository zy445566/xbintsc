/*
 * xbintsc GUI engine — `putImageData` and PNG export for `<canvas>`.
 *
 * `putImageData` writes RGBA bytes straight into the bitmap: it ignores the
 * transform, `globalAlpha` and compositing, exactly as the canvas API requires.
 * PNG export writes the bitmap back out for `toDataURL`/`toBlob`; it uses a
 * zlib "stored" stream (no compression) so the engine needs no deflate
 * dependency, which is enough for the small UI snapshots pages take.
 */

#include "canvas.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "perf.h"
#include "png_encode.h"

namespace xtgui {

void Canvas2D::set_image_data(const std::vector<unsigned char> &rgba, int data_width,
                              int data_height, int dx, int dy, int dirty_x, int dirty_y,
                              int dirty_width, int dirty_height) {
  if (data_width <= 0 || data_height <= 0) return;
  if (rgba.size() < (size_t)data_width * (size_t)data_height * 4) return;
  int source_x0 = 0;
  int source_y0 = 0;
  int source_x1 = data_width;
  int source_y1 = data_height;
  /* The optional dirty rectangle is in image coordinates. */
  if (dirty_width > 0 && dirty_height > 0) {
    source_x0 = std::max(0, dirty_x);
    source_y0 = std::max(0, dirty_y);
    source_x1 = std::min(data_width, dirty_x + dirty_width);
    source_y1 = std::min(data_height, dirty_y + dirty_height);
  }
  if (source_x1 <= source_x0 || source_y1 <= source_y0) return;
  int dest_x0 = std::max(0, dx + source_x0);
  int dest_y0 = std::max(0, dy + source_y0);
  int dest_x1 = std::min(image_.width, dx + source_x1);
  int dest_y1 = std::min(image_.height, dy + source_y1);
  mark_dirty((float)dest_x0, (float)dest_y0, (float)dest_x1, (float)dest_y1);
  for (int py = dest_y0; py < dest_y1; py++) {
    int source_row = py - dy;
    const unsigned char *src =
        rgba.data() + ((size_t)source_row * (size_t)data_width + (size_t)(dest_x0 - dx)) * 4;
    unsigned char *dst =
        image_.pixels.data() + ((size_t)py * (size_t)image_.width + (size_t)dest_x0) * 4;
    memcpy(dst, src, (size_t)(dest_x1 - dest_x0) * 4);
  }
  g_perf_frame.canvasDraws += 1;
  generation_++;
}

bool Canvas2D::encode_png(std::vector<unsigned char> *out) const {
  return encode_rgba8_png(image_.pixels.data(), image_.width, image_.height, out);
}

}  // namespace xtgui
