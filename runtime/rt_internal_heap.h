/*
 * xbintsc runtime — the heap: allocation kinds, the common header and the
 * collector.
 *
 * Included by `rt_internal.h` first, because every heap layout in the other
 * internal headers starts with `xt_header`.
 *
 * The collector is a non-moving mark-sweep over the linked list of every
 * allocation. Roots are (a) explicitly registered value slots, (b) root
 * providers registered by runtime subsystems and extensions, and (c) a
 * conservative scan of the active C stack (plus a setjmp buffer for the
 * callee-saved registers). Heap objects are traced precisely for their own
 * value fields, with a conservative scan of their payload for the raw pointer
 * fields that older code still stores directly.
 */

#ifndef XT_RT_INTERNAL_HEAP_H
#define XT_RT_INTERNAL_HEAP_H

/* Allocation kinds recorded in `xt_header.kind`. */
#define XT_OBJECT_KIND_STRING 1
#define XT_OBJECT_KIND_OBJECT 2
#define XT_OBJECT_KIND_ARRAY 3
#define XT_OBJECT_KIND_FUNCTION 4
#define XT_OBJECT_KIND_PROMISE 5
#define XT_OBJECT_KIND_MAP 6
#define XT_OBJECT_KIND_SET 7
#define XT_OBJECT_KIND_DATE 8
#define XT_OBJECT_KIND_REGEXP 9
#define XT_OBJECT_KIND_SYMBOL 10
#define XT_OBJECT_KIND_BIGINT 11
#define XT_OBJECT_KIND_ERROR 12
#define XT_OBJECT_KIND_GENERATOR 13
#define XT_OBJECT_KIND_ITERATOR 14
#define XT_OBJECT_KIND_ASYNC 15
#define XT_OBJECT_KIND_ASYNC_ITERATOR 16
#define XT_OBJECT_KIND_WEAK_MAP 17
#define XT_OBJECT_KIND_WEAK_SET 18
#define XT_OBJECT_KIND_WEAK_REF 19
/* An ArrayBuffer: an ordinary object whose *bytes* live in a plain `uint8_t`
 * block instead of boxed values. Typed arrays and DataViews index that block
 * directly, which is the difference between a geometry loop running at memory
 * speed and one paying a runtime call per byte. */
#define XT_OBJECT_KIND_ARRAY_BUFFER 20

/* Common header for every heap object. `flags` bit 0 is the collector's mark
 * bit; it is cleared on every surviving object at the end of a sweep. */
typedef struct xt_header {
  uint8_t kind;
  uint8_t flags;
  uint16_t reserved;
  uint32_t size;
  struct xt_header *gc_next;
} xt_header;

#define XT_GC_MARK 0x01u
/** Block came from the small-block pool (see `xt_alloc.c`); the collector
 * returns it to its size class instead of `free`. */
#define XT_GC_POOLED 0x02u

/**
 * Whether an allocation kind is an ordinary object with a property bag — the
 * kinds the generic `xt_object_get`/`xt_set`/`keys`/inspect paths accept.
 *
 * An ArrayBuffer is one of them: it is an object that *also* owns a byte block,
 * so its `byteLength`/`slice` stay ordinary properties and `Object.keys`
 * behaves like it does for any other object.
 */
static inline int xt_kind_is_object(int kind) {
  return kind == XT_OBJECT_KIND_OBJECT || kind == XT_OBJECT_KIND_ERROR ||
         kind == XT_OBJECT_KIND_ARRAY_BUFFER;
}

/* Allocation and garbage collection (xt_alloc.c). */
void *xt_alloc(size_t size, int kind);

/* Record the current stack as the base of the root set. Call once, as early as
 * possible, before any allocation (generated `main` does this). */
void xt_gc_init(void);
/* Record the high bound of the main stack. The generated `main` passes the
 * address of one of its own locals, which lives above every frame its callees
 * ever use, so the conservative scan reaches spilled roots. Without this the
 * bound would be taken from inside the runtime and would cut off the top of
 * the caller's frame. Safe to call before `xt_gc_init`. */
void xt_gc_set_stack_base(void *base);
/* Enable automatic collection once the heap crosses the threshold. Programs
 * that never arm the collector still get `xt_gc_collect()` on demand. */
void xt_gc_arm(void);
/* Run a full collection now. Re-entrant calls are ignored. */
void xt_gc_collect(void);
/* Release the payload and the block of a swept object (xt_gc_release.c). */
void xt_gc_release(xt_header *header);
/* Override the automatic trigger threshold (bytes of live heap). */
void xt_gc_set_threshold(size_t bytes);

/* Small-block buffers allocated outside the collector (an object's property
 * table, an array's items). `xt_raw_realloc` copies through a new block. */
void *xt_pool_alloc(size_t size);
void xt_pool_free_block(void *block, size_t size);
void *xt_raw_alloc(size_t size);
void xt_raw_free(void *pointer);
void *xt_raw_realloc(void *pointer, size_t new_size);
extern _Thread_local int xt_gc_worker_thread;
void xt_gc_verify_payloads(void); /* XT_GC_VERIFY=1 */
void xt_gc_debug_record_free(uintptr_t address, size_t size, int kind);
int xt_gc_debug_describe(uintptr_t address, char *out, size_t capacity);
void xt_gc_verify_rejected(uintptr_t address); /* XT_GC_VERIFY */

/* Explicit roots (`xt_gc_add_root`, `xt_gc_add_root_range`) and root providers
 * (`xt_gc_register_root_provider`) are part of the public ABI; see `rt_gc.h`. */

/* Track the active C stack so the conservative scan has an upper bound. A
 * generator runs on its own private stack; before switching to a deeper
 * region the caller records where its stack was suspended, so every active
 * region is scanned and suspended callers stay reachable. */
void xt_gc_push_stack(uintptr_t low, uintptr_t high);
void xt_gc_init_main_stack(uintptr_t high);
void xt_gc_suspend(uintptr_t sp);
void xt_gc_pop_stack(void);
size_t xt_gc_stack_region_count(void);
void xt_gc_stack_region_bounds(size_t index, uintptr_t current, uintptr_t *low, uintptr_t *high);
/* Marking primitives used by per-kind trace hooks (`xt_gc_mark_value` itself is
 * public; see `rt_gc.h`). */
void xt_gc_mark_header(xt_header *header);
/* Conservatively mark every pointer-sized word in `[base, base + bytes)`. */
void xt_gc_scan_region(const void *base, size_t bytes);

/* Weak-reference processing. `xt_weak_gc_process_once` marks values whose
 * WeakMap key is already marked and returns 1 when it marked anything (the
 * caller repeats until the ephemeron fixed point). `xt_weak_gc_clear` empties
 * WeakRefs whose target stayed unmarked, and `xt_weak_gc_compact` drops dead
 * WeakMap/WeakSet entries. */
int xt_weak_gc_process_once(void);
void xt_weak_gc_clear(void);
void xt_weak_gc_compact(void);
/* Mark-state queries used by the weak-reference pass. */
int xt_gc_value_is_marked(xt_value value);
/* Iterate every allocation (used by the weak-reference pass). */
xt_header *xt_gc_heap_head(void);

#endif /* XT_RT_INTERNAL_HEAP_H */
