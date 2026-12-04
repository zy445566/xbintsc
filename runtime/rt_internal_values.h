/*
 * xbintsc runtime — BigInt, symbols and value-level helpers.
 *
 * Included by `rt_internal.h` after the heap and string headers. The BigInt
 * representation and its arithmetic, the Symbol table, and the two conversions
 * that several translation units share (`ToInt32`, value equality).
 */

#ifndef XT_RT_INTERNAL_VALUES_H
#define XT_RT_INTERNAL_VALUES_H

/* Sign-magnitude arbitrary-precision integer; see xt_bigint.c. */
typedef struct {
  xt_header header;
  int32_t sign; /* -1, 0 or 1 */
  uint32_t length;
  uint32_t capacity;
  uint32_t *limbs;
} xt_bigint;

/* BigInt runtime (xt_bigint.c). */
int xt_is_bigint(xt_value value);
double xt_bigint_to_double_value(xt_value value);
xt_value xt_bigint_to_string_radix(xt_value value, int radix);
xt_value xt_bigint_to_decimal(xt_value value);
xt_value xt_bigint_from_i64(int64_t value);
xt_value xt_bigint_from_double(double value);
xt_value xt_bigint_neg(xt_value value);
xt_value xt_bigint_add(xt_value a, xt_value b);
xt_value xt_bigint_sub(xt_value a, xt_value b);
xt_value xt_bigint_mul(xt_value a, xt_value b);
xt_value xt_bigint_div(xt_value a, xt_value b);
xt_value xt_bigint_mod(xt_value a, xt_value b);
xt_value xt_bigint_pow(xt_value a, xt_value b);
xt_value xt_bigint_bit_and(xt_value a, xt_value b);
xt_value xt_bigint_bit_or(xt_value a, xt_value b);
xt_value xt_bigint_bit_xor(xt_value a, xt_value b);
xt_value xt_bigint_bit_not(xt_value a);
xt_value xt_bigint_shl(xt_value a, xt_value b);
xt_value xt_bigint_shr(xt_value a, xt_value b);
int xt_bigint_compare(xt_value a, xt_value b);
int xt_bigint_compare_double(xt_value a, double b);
xt_value xt_bigint_method(xt_value target, const char *method, int32_t argc, xt_value *argv, int *handled);

/* Symbols (xt_symbol.c). */
int xt_is_symbol(xt_value value);
xt_value xt_symbol_new(xt_value description);
xt_value xt_symbol_description(xt_value value);
xt_value xt_symbol_to_string(xt_value value);
xt_value xt_symbol_well_known(const char *name);
xt_value xt_object_own_property_symbols(xt_value value);

/* `ToInt32` for the bit operators and array indices (xt_values.c). */
int32_t xt_to_int32(xt_value v);

/* JSON helpers used by Promise / Map immutability checks. */
int xt_value_equals(xt_value a, xt_value b);

#endif /* XT_RT_INTERNAL_VALUES_H */
