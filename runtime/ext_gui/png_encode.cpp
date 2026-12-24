#include "png_encode.h"

#include <algorithm>
#include <cstddef>
#include <cstdint>

namespace xtgui {
namespace {

uint32_t crc32_update(uint32_t crc, const unsigned char *data, size_t length) {
  crc = ~crc;
  for (size_t i = 0; i < length; i++) {
    crc ^= data[i];
    for (int bit = 0; bit < 8; bit++) {
      crc = (crc >> 1) ^ (0xEDB88320u & (uint32_t)(-(int32_t)(crc & 1u)));
    }
  }
  return ~crc;
}

void append_u32(std::vector<unsigned char> *out, uint32_t value) {
  out->push_back((unsigned char)(value >> 24));
  out->push_back((unsigned char)(value >> 16));
  out->push_back((unsigned char)(value >> 8));
  out->push_back((unsigned char)value);
}

void append_chunk(std::vector<unsigned char> *out, const char type[4],
                  const std::vector<unsigned char> &data) {
  append_u32(out, (uint32_t)data.size());
  size_t crc_start = out->size();
  out->insert(out->end(), type, type + 4);
  out->insert(out->end(), data.begin(), data.end());
  uint32_t crc = crc32_update(0, out->data() + crc_start, out->size() - crc_start);
  append_u32(out, crc);
}

uint32_t adler32(const std::vector<unsigned char> &data) {
  uint32_t a = 1;
  uint32_t b = 0;
  for (unsigned char byte : data) {
    a = (a + byte) % 65521u;
    b = (b + a) % 65521u;
  }
  return (b << 16) | a;
}

/** zlib stream with uncompressed (stored) deflate blocks. */
std::vector<unsigned char> zlib_store(const std::vector<unsigned char> &data) {
  std::vector<unsigned char> out;
  out.push_back(0x78);
  out.push_back(0x01);
  size_t offset = 0;
  do {
    size_t chunk = std::min<size_t>(65535, data.size() - offset);
    bool last = offset + chunk >= data.size();
    out.push_back(last ? 1 : 0);
    out.push_back((unsigned char)(chunk & 0xFF));
    out.push_back((unsigned char)(chunk >> 8));
    out.push_back((unsigned char)(~chunk & 0xFF));
    out.push_back((unsigned char)((~chunk >> 8) & 0xFF));
    out.insert(out.end(), data.begin() + offset, data.begin() + offset + chunk);
    offset += chunk;
  } while (offset < data.size());
  append_u32(&out, adler32(data));
  return out;
}

}  // namespace

bool encode_rgba8_png(const unsigned char *pixels, int width, int height,
                      std::vector<unsigned char> *out) {
  if (pixels == nullptr || out == nullptr || width <= 0 || height <= 0) return false;
  out->clear();
  static const unsigned char signature[8] = {0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A};
  out->insert(out->end(), signature, signature + 8);

  std::vector<unsigned char> header;
  append_u32(&header, (uint32_t)width);
  append_u32(&header, (uint32_t)height);
  header.push_back(8);  // bit depth
  header.push_back(6);  // colour type: RGBA
  header.push_back(0);  // compression
  header.push_back(0);  // filter
  header.push_back(0);  // interlace
  append_chunk(out, "IHDR", header);

  std::vector<unsigned char> raw;
  raw.reserve(((size_t)width * 4 + 1) * (size_t)height);
  for (int y = 0; y < height; y++) {
    raw.push_back(0);  // filter type: none
    const unsigned char *row = pixels + (size_t)y * (size_t)width * 4;
    raw.insert(raw.end(), row, row + (size_t)width * 4);
  }
  append_chunk(out, "IDAT", zlib_store(raw));
  append_chunk(out, "IEND", std::vector<unsigned char>());
  return true;
}

}  // namespace xtgui
