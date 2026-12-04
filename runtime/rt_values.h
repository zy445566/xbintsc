/*
 * xbintsc runtime ABI — values and operators.
 *
 * Included by `rt.h`. Constructors for every value kind (including BigInt and
 * Symbol), the conversions and the arithmetic / comparison operators that
 * generated code calls for the corresponding TypeScript operators.
 */

#ifndef XT_RT_VALUES_H
#define XT_RT_VALUES_H

/* -- constructors -------------------------------------------------------- */
xt_value xt_undefined(void);
xt_value xt_null(void);
xt_value xt_bool(int b);
xt_value xt_number(double d);
xt_value xt_string_new(const char *data, size_t len);
xt_value xt_string_from_cstr(const char *data);
/** Raw UTF-8 bytes of a string value (NULL for non-strings); not NUL-safe.
 * Materialises a lazily concatenated string, so the returned pointer is stable
 * until the string is collected. */
const char *xt_string_data(xt_value value);
/** Byte length of the UTF-8 storage (what I/O and C extensions consume). */
int32_t xt_string_length_value(xt_value value);
/** JavaScript `String.prototype.length`: UTF-16 code units. */
int32_t xt_string_utf16_length_value(xt_value value);

/* -- bigint -------------------------------------------------------------- */
xt_value xt_bigint_from_string(const char *data, size_t len);
xt_value xt_bigint_ctor(int32_t argc, xt_value *argv);
xt_value xt_bigint_static(xt_value name, int32_t argc, xt_value *argv);

/* -- symbols -------------------------------------------------------------- */
/** Implements `Symbol(description)`. */
xt_value xt_symbol(int32_t argc, xt_value *argv);
/** Implements `Symbol.<name>(...)` statics (`for`, `keyFor`). */
xt_value xt_symbol_static(xt_value name, int32_t argc, xt_value *argv);
/** Reads a well-known symbol (`Symbol.iterator`, ...). */
xt_value xt_symbol_get(xt_value name);

/* -- conversions ---------------------------------------------------------- */
int xt_truthy(xt_value v);
double xt_to_number(xt_value v);
xt_value xt_to_string(xt_value v);
xt_value xt_typeof(xt_value v);

/* -- arithmetic ----------------------------------------------------------- */
xt_value xt_add(xt_value a, xt_value b);
xt_value xt_sub(xt_value a, xt_value b);
xt_value xt_mul(xt_value a, xt_value b);
xt_value xt_div(xt_value a, xt_value b);
xt_value xt_mod(xt_value a, xt_value b);
xt_value xt_pow(xt_value a, xt_value b);
xt_value xt_neg(xt_value a);
xt_value xt_pos(xt_value a);
xt_value xt_bit_and(xt_value a, xt_value b);
xt_value xt_bit_or(xt_value a, xt_value b);
xt_value xt_bit_xor(xt_value a, xt_value b);
xt_value xt_bit_not(xt_value a);
xt_value xt_shl(xt_value a, xt_value b);
xt_value xt_shr(xt_value a, xt_value b);
xt_value xt_ushr(xt_value a, xt_value b);

/* -- comparison (returns a boolean value) --------------------------------- */
xt_value xt_lt(xt_value a, xt_value b);
xt_value xt_le(xt_value a, xt_value b);
xt_value xt_gt(xt_value a, xt_value b);
xt_value xt_ge(xt_value a, xt_value b);
xt_value xt_eq(xt_value a, xt_value b);
xt_value xt_ne(xt_value a, xt_value b);
xt_value xt_seq(xt_value a, xt_value b);
xt_value xt_sne(xt_value a, xt_value b);
xt_value xt_not(xt_value a);
/** True for `null` and `undefined` (the `??` test). */
xt_value xt_is_nullish(xt_value value);

#endif /* XT_RT_VALUES_H */
