/*
 * xbintsc runtime ABI.
 *
 * The runtime is the boundary between generated LLVM IR and the operating
 * system. Every JavaScript value that flows through generated code is an
 * `xt_value` (a 64-bit NaN-boxed word). The compiler emits calls into the
 * functions declared here; linking `libxtrt.a` (or the object file) provides
 * their implementations.
 *
 * This header holds the value model itself (the tag layout and the double
 * conversion helpers); the entry points are split by subsystem into the
 * `rt_<area>.h` headers included below. Together they are one ABI, so the
 * compiler, the runtime and any extension module (node/bun shims, ...) agree on
 * representation without sharing implementation details. Each group header
 * assumes the declarations above it, which is why they are only included here,
 * in this order.
 */
#ifndef xbintsc_RUNTIME_H
#define xbintsc_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

/* POSIX `ssize_t` is not exposed by the MSVC/UCRT headers clang uses on
 * Windows (every Unix libc defines it). Alias the Windows pointer-sized signed
 * integer so the runtime's POSIX shims compile unchanged. */
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
typedef intptr_t ssize_t;
#define _SSIZE_T_DEFINED
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t xt_value;

/* Separator for paths the runtime renders into program-visible artifacts: the
 * `path` module's results and `file://` URLs. This is deliberately NOT selected
 * by `#if defined(_WIN32)`: every host must emit the same bytes (Windows
 * accepts `/` everywhere), which is what keeps output comparable across
 * platforms and reproducible in the self-hosting fixpoint. Native filesystem
 * paths — diagnostics, `import.meta.filename`, `process.cwd()` — keep the host
 * separator and never use this constant. */
#define XT_ARTIFACT_PATH_SEPARATOR '/'

#if XT_ARTIFACT_PATH_SEPARATOR != '/'
#error "XT_ARTIFACT_PATH_SEPARATOR is the canonical artifact separator; it must not vary by platform"
#endif

/* Tag layout (top 16 bits). Values whose tag bits are not 0xFFF8.. are
 * doubles, so ordinary numbers travel unboxed. */
#define XT_TAG_MASK 0xFFFF000000000000ULL
#define XT_NUMBER_MASK 0xFFF8000000000000ULL

#define XT_TAG_UNDEFINED 0xFFF8000000000000ULL
#define XT_TAG_NULL 0xFFF9000000000000ULL
#define XT_TAG_FALSE 0xFFFA000000000000ULL
#define XT_TAG_BIGINT 0xFFFB000000000000ULL
#define XT_TAG_STRING 0xFFFC000000000000ULL
#define XT_TAG_OBJECT 0xFFFD000000000000ULL
#define XT_TAG_ARRAY 0xFFFE000000000000ULL
#define XT_TAG_FUNCTION 0xFFFF000000000000ULL

#define XT_PAYLOAD_MASK 0x0000FFFFFFFFFFFFULL

#define XT_IS_NUMBER(v) (((v) & XT_NUMBER_MASK) != XT_NUMBER_MASK)
#define XT_IS_TAGGED(v, tag) (((v) & XT_TAG_MASK) == (tag))
#define XT_IS_UNDEFINED(v) ((v) == XT_TAG_UNDEFINED)
#define XT_IS_NULL(v) ((v) == XT_TAG_NULL)
#define XT_IS_BOOL(v) (((v) & ~0x1ULL) == XT_TAG_FALSE)
#define XT_IS_BIGINT(v) XT_IS_TAGGED(v, XT_TAG_BIGINT)
#define XT_IS_STRING(v) XT_IS_TAGGED(v, XT_TAG_STRING)
#define XT_IS_OBJECT(v) XT_IS_TAGGED(v, XT_TAG_OBJECT)
#define XT_IS_ARRAY(v) XT_IS_TAGGED(v, XT_TAG_ARRAY)
#define XT_IS_FUNCTION(v) XT_IS_TAGGED(v, XT_TAG_FUNCTION)
#define XT_IS_HEAP(v) (((v) & XT_NUMBER_MASK) == XT_NUMBER_MASK)

#define XT_GET_PTR(v) ((void *)(uintptr_t)((v) & XT_PAYLOAD_MASK))
#define XT_FROM_PTR(tag, p) ((xt_value)((tag) | ((uintptr_t)(p) & XT_PAYLOAD_MASK)))

#define XT_UNDEFINED XT_TAG_UNDEFINED
#define XT_NULL XT_TAG_NULL
#define XT_FALSE XT_TAG_FALSE
#define XT_TRUE (XT_TAG_FALSE | 0x1ULL)

/* Double <-> value helpers. */
static inline xt_value xt_from_double(double d) {
  xt_value v;
  __builtin_memcpy(&v, &d, sizeof(v));
  /* Canonicalise NaNs so they never collide with the tag space. */
  if (!XT_IS_NUMBER(v)) {
    double nan = 0.0 / 0.0;
    __builtin_memcpy(&v, &nan, sizeof(v));
  }
  return v;
}

static inline double xt_to_double(xt_value v) {
  double d;
  __builtin_memcpy(&d, &v, sizeof(d));
  return d;
}

#include "rt_values.h"
#include "rt_functions.h"
#include "rt_containers.h"
#include "rt_stdlib.h"
#include "rt_events.h"
#include "rt_io.h"
#include "rt_program.h"
#include "rt_gc.h"
#include "rt_binary.h"
#include "rt_host.h"

#ifdef __cplusplus
}
#endif

#endif /* xbintsc_RUNTIME_H */
