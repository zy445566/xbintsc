/*
 * xbintsc GUI engine — UTF-8 storage / UTF-16 code-unit helpers used by the
 * form-control DOM selection API. Kept apart from form_state.cpp so the state
 * machine and the encoding conversions each stay within a reviewable unit.
 */

#include "form_state.h"

#include <cstddef>
#include <cstdint>
#include <string>

namespace xtgui {
namespace {

/** Decode one UTF-8/WTF-8 code point; invalid bytes are taken verbatim. */
uint32_t decodeCodePoint(const std::string &text, size_t offset, size_t *width) {
  const unsigned char *s = (const unsigned char *)text.data();
  size_t length = text.size();
  unsigned char c = s[offset];
  if (c < 0x80) {
    *width = 1;
    return c;
  }
  if ((c & 0xE0) == 0xC0 && offset + 1 < length) {
    *width = 2;
    return ((uint32_t)(c & 0x1F) << 6) | (s[offset + 1] & 0x3F);
  }
  if ((c & 0xF0) == 0xE0 && offset + 2 < length) {
    *width = 3;
    return ((uint32_t)(c & 0x0F) << 12) | ((uint32_t)(s[offset + 1] & 0x3F) << 6) |
           (s[offset + 2] & 0x3F);
  }
  if ((c & 0xF8) == 0xF0 && offset + 3 < length) {
    *width = 4;
    return ((uint32_t)(c & 0x07) << 18) | ((uint32_t)(s[offset + 1] & 0x3F) << 12) |
           ((uint32_t)(s[offset + 2] & 0x3F) << 6) | (s[offset + 3] & 0x3F);
  }
  *width = 1;
  return c;
}

int codePointUnits(uint32_t code) { return code >= 0x10000 ? 2 : 1; }

}  // namespace

size_t xt_form_utf16_length(const std::string &text) {
  size_t units = 0;
  size_t offset = 0;
  while (offset < text.size()) {
    size_t width = 0;
    uint32_t code = decodeCodePoint(text, offset, &width);
    units += (size_t)codePointUnits(code);
    offset += width;
  }
  return units;
}

size_t xt_form_utf16_byte(const std::string &text, size_t units) {
  size_t offset = 0;
  size_t current = 0;
  while (offset < text.size()) {
    if (current >= units) return offset;
    size_t width = 0;
    uint32_t code = decodeCodePoint(text, offset, &width);
    int count = codePointUnits(code);
    /* A target inside a surrogate pair snaps to the code point's first byte;
     * UTF-8 cannot represent half of a supplementary character. */
    if (current + (size_t)count > units) return offset;
    current += (size_t)count;
    offset += width;
  }
  return text.size();
}

size_t xt_form_utf16_index(const std::string &text, size_t bytes) {
  size_t offset = 0;
  size_t units = 0;
  while (offset < text.size() && offset < bytes) {
    size_t width = 0;
    uint32_t code = decodeCodePoint(text, offset, &width);
    units += (size_t)codePointUnits(code);
    offset += width;
  }
  return units;
}

std::string xt_form_utf16_slice(const std::string &text, size_t start_units, size_t end_units) {
  size_t begin = xt_form_utf16_byte(text, start_units);
  size_t end = xt_form_utf16_byte(text, end_units);
  if (end <= begin) return "";
  return text.substr(begin, end - begin);
}

size_t xt_form_utf16_prev(const std::string &text, size_t units) {
  if (units == 0) return 0;
  size_t offset = 0;
  size_t current = 0;
  size_t previous = 0;
  while (offset < text.size() && current < units) {
    size_t width = 0;
    uint32_t code = decodeCodePoint(text, offset, &width);
    previous = current;
    current += (size_t)codePointUnits(code);
    offset += width;
  }
  return previous;
}

size_t xt_form_utf16_next(const std::string &text, size_t units) {
  size_t offset = 0;
  size_t current = 0;
  while (offset < text.size()) {
    size_t width = 0;
    uint32_t code = decodeCodePoint(text, offset, &width);
    int count = codePointUnits(code);
    if (current >= units) return current + (size_t)count;
    current += (size_t)count;
    offset += width;
  }
  return current;
}

std::string xt_form_mask(const std::string &text) {
  static const char kBullet[] = "\xE2\x80\xA2";
  std::string out;
  size_t offset = 0;
  while (offset < text.size()) {
    size_t width = 0;
    (void)decodeCodePoint(text, offset, &width);
    out.append(kBullet, 3);
    offset += width;
  }
  return out;
}

}  // namespace xtgui
