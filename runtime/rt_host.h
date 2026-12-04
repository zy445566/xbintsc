/*
 * xbintsc runtime — runtime-provided host modules and Web-platform globals.
 *
 * Included by `rt.h`. These are the `xt_*` entry points the compiler emits for
 * the `node:` modules the runtime implements itself (`node:url`,
 * `node:crypto`, `node:child_process`), for the Web-platform globals that share
 * their machinery (`crypto`, `fetch`), and for the OS entropy helpers all of
 * them draw from.
 *
 * They sit here rather than in `rt.h` so that header stays within the
 * repository's file-size budget; the two are one ABI, split by feature area.
 */

#ifndef XT_RT_HOST_H
#define XT_RT_HOST_H

/* -- node:url ------------------------------------------------------------- */
xt_value xt_url_ctor(int32_t argc, xt_value *argv);
/** Resolve a `fetch` reference to a filesystem path (file: URLs and relative paths). */
int xt_url_file_path(const char *url, char *out, size_t size);
xt_value xt_url_path_to_file_url(int32_t argc, xt_value *argv);
xt_value xt_url_file_url_to_path(int32_t argc, xt_value *argv);

/* -- node:crypto ---------------------------------------------------------- */
xt_value xt_crypto_create_hash(int32_t argc, xt_value *argv);

/* -- entropy (xt_random.c) ------------------------------------------------ */
/** Fill `out` with `length` bytes from the OS CSPRNG. Returns 0 on success. */
int xt_secure_random(uint8_t *out, size_t length);
/** A 64-bit value from the process-wide xoshiro256** generator (seeded from the
 * OS CSPRNG). Never returns a constant stream. */
uint64_t xt_random_u64(void);
/** Uniform double in `[0, 1)` with 53 random bits. */
double xt_random_double(void);
/** Uniform integer in `[0, bound)` (rejection sampling; `bound` 0 returns 0). */
uint64_t xt_random_below(uint64_t bound);

/* -- Web Crypto surface (xt_crypto.c) ------------------------------------ */
/** `crypto.<method>(...)` (namespace call lowering). */
xt_value xt_crypto_static(xt_value name, int32_t argc, xt_value *argv);
/** `crypto.<property>` read as a value (closures for the methods). */
xt_value xt_crypto_get(xt_value name);
/** The first-class `crypto` object (`const c = crypto`). */
xt_value xt_crypto_object(int32_t argc, xt_value *argv);
/** The `webcrypto` object re-exported by `node:crypto`. */
xt_value xt_crypto_webcrypto(int32_t argc, xt_value *argv);

/* -- node:child_process --------------------------------------------------- */
xt_value xt_child_process_spawn_sync(int32_t argc, xt_value *argv);

/* -- fetch ---------------------------------------------------------------- */
/** Implements the global `fetch(input, init)`; returns a settled promise. */
xt_value xt_fetch(int32_t argc, xt_value *argv);

#endif /* XT_RT_HOST_H */
