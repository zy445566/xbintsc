/*
 * `timegm` and `gmtime_r` are POSIX extensions that the MSVC/UCRT headers do
 * not provide, so wrap the MSVC-style equivalents for every `_WIN32` build.
 */
#if defined(_WIN32)
static time_t xt_timegm(struct tm *tm) { return (time_t)_mkgmtime64(tm); }
static struct tm *xt_gmtime_r(const time_t *timer, struct tm *buf) {
  return gmtime_s(buf, timer) == 0 ? buf : NULL;
}
static struct tm *xt_localtime_r(const time_t *timer, struct tm *buf) {
  return localtime_s(buf, timer) == 0 ? buf : NULL;
}
#else
static time_t xt_timegm(struct tm *tm) { return timegm(tm); }
static struct tm *xt_gmtime_r(const time_t *timer, struct tm *buf) { return gmtime_r(timer, buf); }
static struct tm *xt_localtime_r(const time_t *timer, struct tm *buf) { return localtime_r(timer, buf); }
#endif

int xt_value_equals(xt_value a, xt_value b) {
  if (XT_IS_NUMBER(a) && XT_IS_NUMBER(b)) {
    double x = xt_to_double(a);
    double y = xt_to_double(b);
    if (isnan(x) && isnan(y)) return 1;
    return x == y;
  }
  return xt_truthy(xt_seq(a, b));
}

/* `Number.prototype.toString(radix)`: `value` rendered in `radix`.
 *
 * The integer part is emitted with repeated `fmod` (the digits V8 produces),
 * and the fraction is truncated once the residual is within half an ULP of
 * `value`, which is the point where the digits printed so far already parse
 * back to the same double. `delta` is scaled alongside the residual, so the
 * comparison never has to divide by an overflowing power of the radix. The
 * caller validates the radix and special-cases 10 (the decimal formatter
 * already produces the shortest round-tripping digits). */
static xt_value xt_number_to_radix(double value, int radix) {
  static const char digits[] = "0123456789abcdefghijklmnopqrstuvwxyz";
  /* Up to 1074 fraction digits (base 2, subnormal) or 1024 integer digits. */
  char buffer[2200];
  int integerCursor = (int)sizeof(buffer) / 2;
  int fractionCursor = integerCursor;
  if (isnan(value)) return xt_string_from_cstr("NaN");
  if (isinf(value)) return xt_string_from_cstr(value < 0 ? "-Infinity" : "Infinity");
  int negative = value < 0;
  if (negative) value = -value;
  double delta = 0.5 * (nextafter(value, INFINITY) - value);
  double minimumDelta = nextafter(0.0, INFINITY);
  if (delta < minimumDelta) delta = minimumDelta;
  double integerPart = floor(value);
  double fraction = value - integerPart;
  if (integerPart >= 1.0) {
    while (integerPart >= 1.0) {
      double remainder = fmod(integerPart, (double)radix);
      int digit = (int)remainder;
      buffer[--integerCursor] = digits[digit];
      integerPart = (integerPart - remainder) / (double)radix;
    }
  } else {
    buffer[--integerCursor] = '0';
  }
  if (fraction > 0) {
    buffer[fractionCursor++] = '.';
    for (;;) {
      fraction *= (double)radix;
      int digit = (int)fraction;
      buffer[fractionCursor++] = digits[digit];
      fraction -= (double)digit;
      delta *= (double)radix;
      if (fraction <= delta) break;
      if (fractionCursor >= (int)sizeof(buffer) - 2) break;
    }
  }
  if (negative) buffer[--integerCursor] = '-';
  return xt_string_new(buffer + integerCursor, (size_t)(fractionCursor - integerCursor));
}
