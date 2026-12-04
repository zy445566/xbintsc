/*
 * xbintsc runtime — private internals (umbrella header).
 *
 * Every runtime translation unit includes this file. It pulls in `rt.h` (the
 * public ABI generated code calls) and then the private header of each
 * subsystem, so a runtime unit sees one consistent set of layouts and helpers.
 * Nothing here is part of the public ABI: generated code only sees the `xt_*`
 * prototypes in `rt_*.h`.
 *
 * The runtime headers use two naming conventions:
 *   `rt_<area>.h`           the public ABI, included by `rt.h`
 *   `rt_internal_<area>.h`  private layouts and helpers, included here
 *
 * Design notes
 * ------------
 *  * Values are 64-bit NaN-boxed words (`xt_value`). Numbers travel unboxed;
 *    everything else is a tagged pointer into an allocation arena.
 *  * The allocator is a bump arena. It never frees, which keeps the generated
 *    code free of write barriers and makes the first implementation small and
 *    predictable. Replacing it with a precise/conservative collector is an
 *    isolated change behind `xt_alloc` plus root registration.
 *  * Strings are stored as UTF-8 (with lone surrogate halves kept as WTF-8) but
 *    expose JavaScript's UTF-16 view: `length`, indexing, slicing, searching
 *    and splitting all count UTF-16 code units. `xt_string_length` is the raw
 *    byte length (what extensions and I/O need), while
 *    `xt_string_utf16_length` is the JavaScript `.length`. Concatenation is
 *    lazy: a `+` between two non-empty strings builds an immutable cons node
 *    (`flat == NULL`) and the bytes are materialised once, on first
 *    observation, by `xt_string_bytes`. This keeps `s += x` in a loop linear
 *    instead of copying the accumulated prefix every iteration.
 *  * Objects use a small linear property list. Fine for the language subset
 *    xbintsc targets today; swap for a hash map when the profile demands it.
 */

#ifndef XT_RT_INTERNAL_H
#define XT_RT_INTERNAL_H

#include "rt.h"
#include <setjmp.h>
#include <stddef.h>
#include <stdint.h>

/* The private headers are listed in dependency order: every heap layout starts
 * with `xt_header`, a function names an `xt_string`, the containers and the
 * standard library build on the object model, and the coroutine runtime `jmp`s
 * through the exception frames. A header therefore assumes the declarations of
 * every header above it, which is why they are only included here. */
#include "rt_internal_heap.h"
#include "rt_internal_strings.h"
#include "rt_internal_values.h"
#include "rt_internal_objects.h"
#include "rt_internal_collections.h"
#include "rt_internal_execution.h"
#include "rt_internal_io.h"
#include "rt_internal_stdlib.h"
#include "rt_internal_time.h"

/* Opt-in runtime call counters (`XT_PROFILE=1`, see xt_profile.c). */
#include "rt_internal_profile.h"

/* Binary data, the Web platform surfaces and asynchronous I/O are whole
 * subsystems in their own headers; a runtime unit that includes this umbrella
 * gets them too. */
#include "rt_internal_binary.h"
#include "rt_internal_web.h"
#include "rt_internal_async_io.h"

#endif /* XT_RT_INTERNAL_H */
