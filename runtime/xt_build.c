/*
 * xbintsc runtime — build metadata.
 *
 * The generated `main` calls `xt_set_build_info` with the compiler version and
 * target before the module body runs. `import.meta.build` reads the stamp back
 * as `{ compiler, version, target }`, so a program can ask whether — and by
 * which version — it was compiled by xbintsc.
 *
 * Both values come from the compiler that generated the IR. Nothing here reads
 * the clock, the filesystem or the environment, so a rebuild of the same source
 * by the same compiler produces the same binary (the self-hosting fixpoint
 * compares those artifacts).
 */

#include "rt.h"

#include <string.h>

#define XT_BUILD_FIELD_LENGTH 64

static char xt_build_version[XT_BUILD_FIELD_LENGTH] = "unknown";
static char xt_build_target[XT_BUILD_FIELD_LENGTH] = "unknown";

/* Copy a stamped `(pointer, length)` pair into a NUL-terminated static buffer.
 * The IR passes the byte length rather than relying on the terminator, so a
 * version string that somehow loses its NUL is still copied exactly. */
static void xt_build_copy(char *destination, const char *source, size_t length) {
  if (source == NULL) {
    destination[0] = 0;
    return;
  }
  if (length >= XT_BUILD_FIELD_LENGTH) length = XT_BUILD_FIELD_LENGTH - 1;
  memcpy(destination, source, length);
  destination[length] = 0;
}

void xt_set_build_info(const char *version, size_t version_length, const char *target,
                       size_t target_length) {
  xt_build_copy(xt_build_version, version, version_length);
  xt_build_copy(xt_build_target, target, target_length);
}

xt_value xt_build_info(void) {
  xt_value info = xt_object_new();
  /* `compiler` is not stamped: this runtime is only ever linked into a binary
   * the xbintsc code generator produced, which is the fact being reported. */
  xt_object_set(info, xt_string_from_cstr("compiler"), xt_string_from_cstr("xbintsc"));
  xt_object_set(info, xt_string_from_cstr("version"), xt_string_from_cstr(xt_build_version));
  xt_object_set(info, xt_string_from_cstr("target"), xt_string_from_cstr(xt_build_target));
  return info;
}
