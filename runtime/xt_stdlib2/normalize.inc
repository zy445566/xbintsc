/* -- Unicode normalization (`String.prototype.normalize`) ------------------ */

/*
 * The method surface lives in the always-linked runtime; the Unicode data and
 * the normalization algorithm come from the optional `unicode` link feature.
 * That feature compiles the vendored utf8proc sources plus
 * `runtime/xt_unicode/utf8proc_bridge.c`, whose constructor installs the
 * backend through `xt_unicode_register_normalize`. A program that never reaches
 * `normalize` therefore links no Unicode tables, and the method itself still
 * reports a clear error for a dynamic call site the usage scan could not see.
 *
 * The backend receives the raw WTF-8 bytes. Lone surrogate halves (which
 * JavaScript preserves) are not valid UTF-8, so the bridge keeps them out of
 * utf8proc and normalizes the valid segments around them; a surrogate is a
 * starter with no decomposition, so that split cannot change the result.
 */

#include <stdlib.h>

enum {
  XT_NORMALIZE_NFC = 0,
  XT_NORMALIZE_NFD = 1,
  XT_NORMALIZE_NFKC = 2,
  XT_NORMALIZE_NFKD = 3,
};

static xt_unicode_normalize_fn xt_unicode_normalize_backend = NULL;

void xt_unicode_register_normalize(xt_unicode_normalize_fn backend) {
  xt_unicode_normalize_backend = backend;
}

static int xt_norm_form_of(xt_value formValue) {
  if (formValue == XT_UNDEFINED) return XT_NORMALIZE_NFC;
  xt_string *form = xt_as_string(xt_to_string(formValue));
  const char *name = form ? xt_string_bytes(form) : "";
  if (strcmp(name, "NFC") == 0) return XT_NORMALIZE_NFC;
  if (strcmp(name, "NFD") == 0) return XT_NORMALIZE_NFD;
  if (strcmp(name, "NFKC") == 0) return XT_NORMALIZE_NFKC;
  if (strcmp(name, "NFKD") == 0) return XT_NORMALIZE_NFKD;
  xt_value argument = xt_string_from_cstr(
      "The normalization form should be one of NFC, NFD, NFKC, NFKD.");
  xt_throw(xt_range_error_ctor(1, &argument));
  return XT_NORMALIZE_NFC;
}

xt_value xt_string_normalize(xt_value value, xt_value formValue) {
  /* Form validation comes first, like the specification: an invalid form is a
   * RangeError even when no Unicode backend is linked. */
  int form = xt_norm_form_of(formValue);
  xt_string *s = xt_as_string(value);
  if (!s) return value;
  if (xt_unicode_normalize_backend == NULL) {
    xt_throw(xt_error_from_message(
        "Error: String.prototype.normalize requires the 'unicode' link feature "
        "(build with --feature unicode)"));
    return XT_UNDEFINED;
  }
  if (s->length == 0) return value;
  /* Pure ASCII is invariant under every normalization form. */
  if (xt_string_utf16_length(s) == s->length) return value;

  char *output = NULL;
  size_t output_length = 0;
  if (!xt_unicode_normalize_backend(xt_string_bytes(s), s->length, form, &output, &output_length)) {
    free(output);
    xt_throw(xt_error_from_message("Error: String.prototype.normalize could not normalize the string"));
    return XT_UNDEFINED;
  }
  xt_value result = xt_string_new(output, output_length);
  free(output);
  return result;
}
