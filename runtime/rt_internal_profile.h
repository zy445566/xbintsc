/*
 * xbintsc runtime — opt-in call counters.
 *
 * Included by `rt_internal.h` so every runtime unit can bump a counter with
 * `XT_PROFILE_TICK`; `xt_profile.c` owns the storage and the exit dump. The
 * counters cost one branch when enabled and nothing when unset, so the calls
 * stay in the hot paths.
 */

#ifndef XT_RT_INTERNAL_PROFILE_H
#define XT_RT_INTERNAL_PROFILE_H

enum {
  XT_PROFILE_ALLOC,
  XT_PROFILE_GC,
  XT_PROFILE_MATH,
  XT_PROFILE_SET,
  XT_PROFILE_GET_IC,
  XT_PROFILE_METHOD_IC,
  XT_PROFILE_OBJECT_SET,
  XT_PROFILE_OBJECT_INSERT,
  XT_PROFILE_OBJECT_FIND,
  XT_PROFILE_OBJECT_RESERVE,
  XT_PROFILE_CLOSURE_CALL,
  XT_PROFILE_ARRAY_GET,
  XT_PROFILE_STRING_CSTR,
  XT_PROFILE_TYPED_READ,
  XT_PROFILE_TYPED_WRITE,
  /* Prepared inline-cache outcome: a hit skips the property lookup, an early
   * out is a receiver/key the cache cannot describe (arrays, host views,
   * symbol arithmetic), a miss performs the lookup and refills. */
  XT_PROFILE_IC_HIT,
  XT_PROFILE_IC_EARLY,
  XT_PROFILE_IC_MISS,
  XT_PROFILE_COUNT
};

extern int xt_profile_on;
extern unsigned long long xt_profile_calls[XT_PROFILE_COUNT];
void xt_profile_init(void);
/* Diagnostics for allocation pressure: how many blocks of each object kind are
 * allocated, and which C-string property names are looked up most (the string
 * created by `xt_object_get_cstr` is one allocation per lookup). */
void xt_profile_note_alloc(int kind);
void xt_profile_note_cstr(const char *key);

#define XT_PROFILE_TICK(slot) \
  do {                         \
    if (xt_profile_on) xt_profile_calls[slot]++; \
  } while (0)

#endif /* XT_RT_INTERNAL_PROFILE_H */
