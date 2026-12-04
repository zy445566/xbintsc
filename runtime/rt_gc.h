/*
 * xbintsc runtime ABI — garbage-collector roots.
 *
 * Included by `rt.h`. The collector is non-moving and precise, so a value that
 * lives outside the heap graph (a static prototype cache, a module global, an
 * extension's own container) has to be registered: either as a root slot or
 * through a provider that marks a subsystem's live set on every collection.
 */

#ifndef XT_RT_GC_H
#define XT_RT_GC_H

/* -- garbage collector ---------------------------------------------------- */
/**
 * Register `slot` as a GC root: a static prototype cache or any value cell
 * that lives outside the heap graph. The slot may be registered before it
 * holds a value; it is marked on every collection and registration is
 * idempotent. `xt_gc_add_root_range` registers `count` consecutive cells.
 *
 * A lazily built value must be registered *before* the allocations that build
 * it. A static cell is outside the conservative stack scan, so a collection
 * between storing the value and registering its slot would sweep an object the
 * program still holds.
 */
void xt_gc_add_root(xt_value *slot);
void xt_gc_add_root_range(xt_value *base, size_t count);
/**
 * Register a provider that marks a subsystem's live set when the values are
 * not reachable through value slots (the event loop's timers, a promise
 * microtask queue, an extension that caches values in its own containers).
 * Providers run during every collection and registration is idempotent.
 */
void xt_gc_register_root_provider(void (*provider)(void));
/** Mark `value` (and everything reachable from it) as live. Root providers use
 * this; the collector also marks explicitly registered slots and the C stack. */
void xt_gc_mark_value(xt_value value);

#endif /* XT_RT_GC_H */
