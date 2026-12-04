/*
 * xbintsc runtime — typed-array and ArrayBuffer internals.
 *
 * Included by `rt_internal.h`. `rt_binary.h` is the public counterpart: it
 * declares what generated code and extensions call, while these are the
 * buffer-backed accessors and per-kind helpers the runtime's own standard
 * library uses. The typed-array kind/element readers are part of the public ABI
 * and are declared in `rt_binary.h`.
 */

#ifndef XT_RT_INTERNAL_BINARY_H
#define XT_RT_INTERNAL_BINARY_H

/* Typed arrays (xt_typed_array.c). */
double xt_typed_array_coerce(int kind, double value);
/* Buffer-backed element access; the array must be a typed-array value. */
void xt_typed_array_write(xt_value array, uint32_t index, xt_value value);
xt_value xt_typed_array_buffer_of(xt_value array);
uint32_t xt_typed_array_byte_offset_of(xt_value array);
const char *xt_typed_array_name_of(int kind);

/* ArrayBuffer helpers (xt_array_buffer.c). */
int xt_is_array_buffer(xt_value value);
uint32_t xt_array_buffer_byte_length(xt_value value);
/* The backing bytes, or NULL for a detached/zero-length/unrelated value.
 * `byte_length` receives the buffer's length. Valid until the buffer is
 * detached or resized — callers use it within one operation. */
uint8_t *xt_array_buffer_bytes(xt_value buffer, uint32_t *byte_length);
uint8_t xt_array_buffer_get_byte(xt_value buffer, uint32_t index);
void xt_array_buffer_set_byte(xt_value buffer, uint32_t index, uint8_t value);
xt_value xt_array_buffer_ctor(int32_t argc, xt_value *argv);
/** The `ArrayBuffer.prototype.slice` method value `xt_get` serves. */
xt_value xt_array_buffer_slice_value(void);
/* `byteLength`/`slice` as served from the buffer's kind (XT_UNDEFINED for any
 * other key); shared by `xt_get` and `xt_object_get`. */
xt_value xt_array_buffer_served_property(xt_value buffer, xt_value key);

#endif /* XT_RT_INTERNAL_BINARY_H */
