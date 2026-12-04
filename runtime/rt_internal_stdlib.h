/*
 * xbintsc runtime — standard-library internals.
 *
 * Included by `rt_internal.h` last among the operation headers, because these
 * helpers are shared by the whole standard library: the extended method
 * dispatch tables, the error family constructors and to-string, the Promise
 * prototype methods implemented on top of `then`, and the generic argument /
 * array helpers every builtin uses.
 */

#ifndef XT_RT_INTERNAL_STDLIB_H
#define XT_RT_INTERNAL_STDLIB_H

/* Extended method dispatch (xt_stdlib2.c). `*handled` is set when the method
 * was recognised, allowing an intentional `undefined` result to be returned. */
xt_value xt_ext_array_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);
xt_value xt_ext_string_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);
xt_value xt_ext_number_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);
xt_value xt_ext_object_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);
xt_value xt_ext_container_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);

/* Error family helpers (xt_stdlib2.c). */
xt_value xt_error_to_string(xt_value error);
/* Turn an internal "TypeError: message" / "RangeError: message" string into a
 * real Error-family value so `catch` observes an Error, not a string. */
xt_value xt_error_from_message(const char *message);
xt_value xt_aggregate_error_ctor(int32_t argc, xt_value *argv);

/* Promise prototype methods (xt_promise.c). */
xt_value xt_promise_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);
/** `finally(handler)` built from the `then` machinery. */
xt_value xt_promise_finally(xt_value target, xt_value handler);

/* Standard-library helpers (xt_stdlib.c). */
xt_array *xt_as_array(xt_value value);
xt_value xt_arg_at(int32_t argc, xt_value *argv, int32_t index);

#endif /* XT_RT_INTERNAL_STDLIB_H */
