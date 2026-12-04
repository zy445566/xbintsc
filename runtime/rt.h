/*
 * xbintsc runtime ABI.
 *
 * The runtime is the boundary between generated LLVM IR and the operating
 * system. Every JavaScript value that flows through generated code is an
 * `xt_value` (a 64-bit NaN-boxed word). The compiler emits calls into the
 * functions declared here; linking `libxtrt.a` (or the object file) provides
 * their implementations.
 *
 * Keeping the ABI in a single header lets the compiler, the runtime and any
 * extension module (node/bun shims, ...) agree on representation without
 * sharing implementation details.
 */
#ifndef xbintsc_RUNTIME_H
#define xbintsc_RUNTIME_H

#include <stddef.h>
#include <stdint.h>

/* POSIX `ssize_t` is not exposed by the MSVC/UCRT headers clang uses on
 * Windows (every Unix libc defines it). Alias the Windows pointer-sized signed
 * integer so the runtime's POSIX shims compile unchanged. */
#if defined(_WIN32) && !defined(_SSIZE_T_DEFINED)
typedef intptr_t ssize_t;
#define _SSIZE_T_DEFINED
#endif

#ifdef __cplusplus
extern "C" {
#endif

typedef uint64_t xt_value;

/* Separator for paths the runtime renders into program-visible artifacts: the
 * `path` module's results and `file://` URLs. This is deliberately NOT selected
 * by `#if defined(_WIN32)`: every host must emit the same bytes (Windows
 * accepts `/` everywhere), which is what keeps output comparable across
 * platforms and reproducible in the self-hosting fixpoint. Native filesystem
 * paths — diagnostics, `import.meta.filename`, `process.cwd()` — keep the host
 * separator and never use this constant. */
#define XT_ARTIFACT_PATH_SEPARATOR '/'

#if XT_ARTIFACT_PATH_SEPARATOR != '/'
#error "XT_ARTIFACT_PATH_SEPARATOR is the canonical artifact separator; it must not vary by platform"
#endif

/* Tag layout (top 16 bits). Values whose tag bits are not 0xFFF8.. are
 * doubles, so ordinary numbers travel unboxed. */
#define XT_TAG_MASK 0xFFFF000000000000ULL
#define XT_NUMBER_MASK 0xFFF8000000000000ULL

#define XT_TAG_UNDEFINED 0xFFF8000000000000ULL
#define XT_TAG_NULL 0xFFF9000000000000ULL
#define XT_TAG_FALSE 0xFFFA000000000000ULL
#define XT_TAG_BIGINT 0xFFFB000000000000ULL
#define XT_TAG_STRING 0xFFFC000000000000ULL
#define XT_TAG_OBJECT 0xFFFD000000000000ULL
#define XT_TAG_ARRAY 0xFFFE000000000000ULL
#define XT_TAG_FUNCTION 0xFFFF000000000000ULL

#define XT_PAYLOAD_MASK 0x0000FFFFFFFFFFFFULL

#define XT_IS_NUMBER(v) (((v) & XT_NUMBER_MASK) != XT_NUMBER_MASK)
#define XT_IS_TAGGED(v, tag) (((v) & XT_TAG_MASK) == (tag))
#define XT_IS_UNDEFINED(v) ((v) == XT_TAG_UNDEFINED)
#define XT_IS_NULL(v) ((v) == XT_TAG_NULL)
#define XT_IS_BOOL(v) (((v) & ~0x1ULL) == XT_TAG_FALSE)
#define XT_IS_BIGINT(v) XT_IS_TAGGED(v, XT_TAG_BIGINT)
#define XT_IS_STRING(v) XT_IS_TAGGED(v, XT_TAG_STRING)
#define XT_IS_OBJECT(v) XT_IS_TAGGED(v, XT_TAG_OBJECT)
#define XT_IS_ARRAY(v) XT_IS_TAGGED(v, XT_TAG_ARRAY)
#define XT_IS_FUNCTION(v) XT_IS_TAGGED(v, XT_TAG_FUNCTION)
#define XT_IS_HEAP(v) (((v) & XT_NUMBER_MASK) == XT_NUMBER_MASK)

#define XT_GET_PTR(v) ((void *)(uintptr_t)((v) & XT_PAYLOAD_MASK))
#define XT_FROM_PTR(tag, p) ((xt_value)((tag) | ((uintptr_t)(p) & XT_PAYLOAD_MASK)))

#define XT_UNDEFINED XT_TAG_UNDEFINED
#define XT_NULL XT_TAG_NULL
#define XT_FALSE XT_TAG_FALSE
#define XT_TRUE (XT_TAG_FALSE | 0x1ULL)

/* Double <-> value helpers. */
static inline xt_value xt_from_double(double d) {
  xt_value v;
  __builtin_memcpy(&v, &d, sizeof(v));
  /* Canonicalise NaNs so they never collide with the tag space. */
  if (!XT_IS_NUMBER(v)) {
    double nan = 0.0 / 0.0;
    __builtin_memcpy(&v, &nan, sizeof(v));
  }
  return v;
}

static inline double xt_to_double(xt_value v) {
  double d;
  __builtin_memcpy(&d, &v, sizeof(d));
  return d;
}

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

/* -- function calling convention ----------------------------------------- */
/* Every compiled function has the signature:
 *     xt_value fn(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv);
 * `thisValue` is the JavaScript `this` binding (XT_UNDEFINED for plain calls),
 * `env` is the closure value carrying captured variables, and `argv` carries
 * the actual arguments. */
typedef xt_value (*xt_code_fn)(xt_value thisValue, xt_value env, int32_t argc, xt_value *argv);

xt_value xt_arg(int32_t argc, xt_value *argv, int32_t index);
xt_value xt_closure_new(void *fn, int32_t env_count, xt_value *env);
/** `import(<expr>)`: resolve a specifier against the linked module table. */
xt_value xt_dynamic_import(xt_value table, xt_value specifier);
xt_value xt_closure_call(xt_value fn, int32_t argc, xt_value *argv);
xt_value xt_call_with_this(xt_value fn, xt_value thisValue, int32_t argc, xt_value *argv);
xt_value xt_closure_env(xt_value fn, int32_t index);
int32_t xt_closure_arity(xt_value fn);
xt_value xt_function_set_metadata(xt_value fn, xt_value name, int32_t arity);
xt_value xt_this(void);
xt_value xt_new(xt_value ctor, int32_t argc, xt_value *argv);
/** The global object value (`globalThis` / Node's `global`), a plain bag. */
xt_value xt_global_object(void);
/** The prototype a class chains onto for its `extends` clause. */
xt_value xt_parent_prototype(xt_value ctor);
/** `super(...)` from a derived constructor: see `xt_constructors.c`. */
xt_value xt_super_construct(xt_value thisValue, xt_value owner, xt_value parentProto,
                            int32_t argc, xt_value *argv);
xt_value xt_instance_of(xt_value value, xt_value ctor);
/** `value instanceof <built-in constructor>`; id from `BUILTIN_INSTANCEOF`. */
xt_value xt_instance_of_builtin(xt_value value, int32_t id);
xt_value xt_function_set_prototype(xt_value fn, xt_value proto);
xt_value xt_function_get_prototype(xt_value fn);
/** Mark a closure as a generator so calling it creates a suspended generator. */
xt_value xt_function_set_generator(xt_value fn);
/** Mark a closure as an `async` function so calling it starts a coroutine. */
xt_value xt_function_set_async(xt_value fn);
/** Mark a closure as an `async function*` (generator + async iterator). */
xt_value xt_function_set_async_generator(xt_value fn);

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

/* -- objects -------------------------------------------------------------- */
xt_value xt_object_new(void);
xt_value xt_object_new_with_proto(xt_value proto);

/*
 * Optional dynamic-property hooks.
 *
 * A host object that represents a *view* over external state — the GUI engine's
 * `element.style`, `element.dataset` and `getComputedStyle()` — cannot know its
 * property names when the prototype is built. Such an object installs these
 * hooks; they are consulted only when ordinary property lookup/assignment finds
 * nothing, so real properties and accessors keep precedence.
 *
 * `get` returns `XT_UNDEFINED` when it does not handle the key. `set`, `has`
 * and `remove` return non-zero when they handled the operation; `keys` returns
 * an array of the dynamically visible string keys (or `XT_UNDEFINED`).
 * `data` is the host pointer handed to `xt_object_set_hooks`. Hooks must not
 * store `xt_value`s outside a runtime object the collector can reach.
 */
typedef struct xt_object_hooks {
  xt_value (*get)(xt_value self, xt_value key, void *data);
  int (*set)(xt_value self, xt_value key, xt_value value, void *data);
  int (*has)(xt_value self, xt_value key, void *data);
  int (*remove)(xt_value self, xt_value key, void *data);
  xt_value (*keys)(xt_value self, void *data);
} xt_object_hooks;

/** Install (or clear, with NULL) the dynamic-property hooks of `obj`. */
xt_value xt_object_set_hooks(xt_value obj, const xt_object_hooks *hooks, void *data);
/** The shared `Object.prototype` object (root of the ordinary object chain). */
xt_value xt_object_prototype(void);
/** The shared `Function.prototype` object. */
xt_value xt_function_prototype(void);
/** A function value's own `.prototype` object, created (with `constructor`) on
 *  first use so `Foo.prototype.bar = ...` and `new Foo()` agree. */
xt_value xt_function_prototype_object(xt_value value);
/**
 * Install the built-in methods of `kind` (a constructor name such as "Map") on
 * `proto` as unbound first-class closures, so `Map.prototype.get.bind(m)` works.
 */
void xt_install_proto_methods(xt_value proto, const char *kind);
/** `Function.prototype[Symbol.hasInstance]` (cached). */
xt_value xt_function_has_instance_method(void);
xt_value xt_object_get(xt_value obj, xt_value key);
xt_value xt_object_get_prototype(xt_value obj);
xt_value xt_object_set_prototype(xt_value obj, xt_value proto);
/** Define `get name()` / `set name(v)` accessors on an object. */
xt_value xt_object_define_getter(xt_value obj, xt_value key, xt_value getter);
xt_value xt_object_define_setter(xt_value obj, xt_value key, xt_value setter);
xt_value xt_object_freeze(xt_value obj);
int xt_object_is_frozen(xt_value obj);
xt_value xt_object_from_entries(xt_value entries);
xt_value xt_object_has_own(xt_value obj, xt_value key);
xt_value xt_object_get_cstr(xt_value obj, const char *key);
xt_value xt_object_set(xt_value obj, xt_value key, xt_value value);
xt_value xt_object_has(xt_value obj, xt_value key);
xt_value xt_object_keys(xt_value obj);
xt_value xt_object_values(xt_value obj);
xt_value xt_object_entries(xt_value obj);
xt_value xt_object_assign(int32_t argc, xt_value *argv);
xt_value xt_object_spread(xt_value target, xt_value source);
/** Own enumerable properties of `source` except the keys in `argv` (object rest). */
xt_value xt_object_rest(xt_value source, int32_t argc, xt_value *argv);

/* -- symbols -------------------------------------------------------------- */
/** Implements `Symbol(description)`. */
xt_value xt_symbol(int32_t argc, xt_value *argv);
/** Implements `Symbol.<name>(...)` statics (`for`, `keyFor`). */
xt_value xt_symbol_static(xt_value name, int32_t argc, xt_value *argv);
/** Reads a well-known symbol (`Symbol.iterator`, ...). */
xt_value xt_symbol_get(xt_value name);

/* -- standard library dispatch -------------------------------------------- */
/* -- built-in constructors as first-class values -------------------------- */
/** The first-class value of a built-in constructor (`Array`, `Map`, ...). */
xt_value xt_builtin_constructor(xt_value name);
/** A static method/value of a first-class constructor (`A.isArray`, ...). */
xt_value xt_builtin_static_value(xt_value ctor, xt_value key);
/** The constructor prototype for a runtime object kind (`Map` -> Map.prototype). */
xt_value xt_builtin_prototype_for_kind(int32_t kind);
/** `Array(...)` / `new Array(...)`. */
xt_value xt_array_ctor(int32_t argc, xt_value *argv);
/** `Object(...)` / `new Object(...)`. */
xt_value xt_object_ctor(int32_t argc, xt_value *argv);
/** Call `target[name](...)`, falling back to built-in Array/String methods. */
xt_value xt_call_method(xt_value target, xt_value name, int32_t argc, xt_value *argv);
/** `obj.name(...)` with a monomorphic method inline cache: `cache` points at
 * three zero-initialised i64 words owned by the generated code. A hit calls the
 * cached slot's current value with `target` as `this`; a miss runs the full
 * dispatch and then fills the cache. */
xt_value xt_call_method_ic(xt_value target, xt_value name, int32_t argc, xt_value *argv,
                           int64_t *cache);
/** Implements `Math.<name>(...)`; the name is interned by the compiler. */
xt_value xt_math_call(xt_value name, int32_t argc, xt_value *argv);
/* The first-class `Math` object (function members as native closures). */
xt_value xt_math_object(int32_t argc, xt_value *argv);
/** Implements `JSON.parse` / `JSON.stringify`. */
xt_value xt_json_parse(int32_t argc, xt_value *argv);
xt_value xt_json_stringify(int32_t argc, xt_value *argv);
/** Implements `Array.<name>(...)` statics and the `Array(...)` constructor. */
xt_value xt_array_static(xt_value name, int32_t argc, xt_value *argv);
/** Implements `Object.<name>(...)` statics. */
xt_value xt_object_static(xt_value name, int32_t argc, xt_value *argv);
/** Implements `Number.<name>(...)` / `String.<name>(...)` statics. */
xt_value xt_number_static(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_string_static(xt_value name, int32_t argc, xt_value *argv);
#include "rt_binary.h"
/** Error-family construction and prototype lookup by constructor name. */
xt_value xt_error_ctor_by_name(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_error_prototype(xt_value name);
xt_value xt_error_constructor(xt_value name);
/** Map / Set constructors and dispatch. */
xt_value xt_map_ctor(int32_t argc, xt_value *argv);
xt_value xt_set_ctor(int32_t argc, xt_value *argv);
xt_value xt_date_ctor(int32_t argc, xt_value *argv);
xt_value xt_date_static(xt_value name, int32_t argc, xt_value *argv);
xt_value xt_regexp_ctor(int32_t argc, xt_value *argv);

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
/** Construct a `TypeError` with one message argument (used by `fetch`). */
xt_value xt_type_error_ctor(int32_t argc, xt_value *argv);
/** Construct a `RangeError` with one message argument. */
xt_value xt_range_error_ctor(int32_t argc, xt_value *argv);

/* -- promises / async ----------------------------------------------------- */
xt_value xt_promise_resolve(xt_value value);
xt_value xt_promise_reject(xt_value value);
xt_value xt_promise_ctor(int32_t argc, xt_value *argv);
xt_value xt_promise_static(xt_value name, int32_t argc, xt_value *argv);
/** Unwrap an awaited value: promises yield their value, everything else is itself. */
xt_value xt_await(xt_value value);
/** Run queued promise reactions; called once the program body finishes. */
void xt_drain_microtasks(void);
/** Mark `value` (a promise) as observed, so its rejection is not reported. */
void xt_promise_observe_value(xt_value value);
/**
 * Host hook for an unhandled rejection. Return non-zero when the host reported
 * it and the default fatal exit should be suppressed (the GUI engine turns it
 * into a window `unhandledrejection` event).
 */
typedef int (*xt_unhandled_rejection_handler)(xt_value reason, xt_value promise);
void xt_set_unhandled_rejection_handler(xt_unhandled_rejection_handler handler);
/** Print rejected promises that no handler ever observed; returns how many. */
int xt_promise_report_unhandled(void);

/* -- host event loop ------------------------------------------------------ */
/* A small select(2) reactor for host extensions (node's net/dgram/http). The
 * generated `main` calls `xt_run_event_loop()` after the program body so I/O
 * callbacks can fire; it returns once no descriptors remain registered. */
#define XT_IO_READ 1
#define XT_IO_WRITE 2
typedef void (*xt_io_handler)(void *userdata, int events);
int xt_loop_add(int fd, int events, xt_io_handler handler, void *userdata);
void xt_loop_update(int fd, int events);
void xt_loop_remove(int fd);
void xt_run_event_loop(void);
int xt_loop_has_work(void);

/**
 * Run one iteration of the reactor, waiting up to `timeout_ms` for readiness
 * (`< 0` blocks until an event arrives, `0` polls without sleeping), and then
 * fire any timers that have come due. The wait is shortened to the nearest
 * timer deadline so a timer-only program still sleeps. Returns the number of
 * active watchers (descriptors plus timers) still registered, or a negative
 * value when the wait itself failed.
 *
 * Hosts that own their main loop (a GUI toolkit, an embedder, ...) call this
 * periodically instead of `xt_run_event_loop` so timers, sockets and promise
 * microtasks keep draining between their own events. When there is no work it
 * returns immediately, so a host with no I/O is unaffected.
 */
int xt_loop_poll(int timeout_ms);

/**
 * A host-provided main loop. When set, `xt_run_event_loop` delegates to it
 * instead of blocking on `select(2)`. This lets an extension drive the process
 * main loop (e.g. a window toolkit on the UI thread) while still pumping the
 * reactor through `xt_loop_poll`. Call with `NULL` to restore the default.
 */
typedef void (*xt_main_loop_fn)(void);
void xt_loop_set_main(xt_main_loop_fn fn);

/* -- program termination --------------------------------------------------- */
/*
 * The generated `main` ends with `xt_finish()`, which runs the registered exit
 * hook once (Node's `process` "exit" listeners) and yields the status the
 * program asked for, so `process.exitCode` and `process.exit(n)` reach the
 * shell. Both are core runtime entry points; a program that never touches them
 * links the same code and exits 0.
 */
typedef void (*xt_exit_hook)(void);
/** Register the hook `xt_finish` runs once; replaces any previous hook. */
void xt_at_exit(xt_exit_hook hook);
/** Run the exit hook (at most once) and return the program's exit status. */
int xt_finish(void);
/** Status reported by `xt_finish`; `process.exitCode = n` sets it. */
void xt_set_exit_status(int status);
int xt_get_exit_status(void);

/* -- timers --------------------------------------------------------------- */
/* The JS timer globals, implemented on top of the reactor above. Each returns
 * a numeric id (or `undefined` for the `clear*` pair); callbacks are ordinary
 * closure values and extra arguments after the delay are forwarded to them. */
xt_value xt_set_timeout(int32_t argc, xt_value *argv);
xt_value xt_clear_timeout(int32_t argc, xt_value *argv);
xt_value xt_set_interval(int32_t argc, xt_value *argv);
xt_value xt_clear_interval(int32_t argc, xt_value *argv);
/* Timer ids are numbers; these back `unref()` / `ref()` / `hasRef()`. An
 * unref'd timer still fires while the loop runs for other work, but cannot keep
 * the process alive on its own (Node's semantics; `AbortSignal.timeout` uses
 * it so a one-shot program exits after its response). */
void xt_timer_set_ref(double id, int ref);
int xt_timer_has_ref(double id);
/* `setImmediate` runs on the timer queue with a zero delay; `clearImmediate`
 * is an alias of `clearTimeout` (ids share one namespace). */
xt_value xt_set_immediate(int32_t argc, xt_value *argv);
xt_value xt_clear_immediate(int32_t argc, xt_value *argv);
/* Schedule `callback` on the promise microtask queue (same FIFO as `.then`). */
xt_value xt_queue_microtask(int32_t argc, xt_value *argv);

/* -- global functions ------------------------------------------------------ */
xt_value xt_parse_int(int32_t argc, xt_value *argv);
xt_value xt_parse_float(int32_t argc, xt_value *argv);
xt_value xt_is_nan(int32_t argc, xt_value *argv);
xt_value xt_is_finite(int32_t argc, xt_value *argv);
xt_value xt_encode_uri_component(int32_t argc, xt_value *argv);
xt_value xt_encode_uri(int32_t argc, xt_value *argv);
xt_value xt_decode_uri_component(int32_t argc, xt_value *argv);
xt_value xt_decode_uri(int32_t argc, xt_value *argv);
xt_value xt_number_ctor(int32_t argc, xt_value *argv);
xt_value xt_string_ctor(int32_t argc, xt_value *argv);
xt_value xt_boolean_ctor(int32_t argc, xt_value *argv);
/* Deep clone arrays/objects/Map/Set/Date/RegExp/typed arrays. */
xt_value xt_structured_clone(int32_t argc, xt_value *argv);
/** `key in obj` (the key is the left operand). */
xt_value xt_in(xt_value key, xt_value obj);
/** `delete obj[key]`; removes object properties, clears array elements. */
xt_value xt_delete(xt_value obj, xt_value key);
/** Collect `argv[start..argc)` into a new array (rest parameters). */
xt_value xt_rest_args(int32_t argc, xt_value *argv, int32_t start);

/* -- program arguments ---------------------------------------------------- */
/* Captured from `main` so host extensions can expose `process.argv`. */
void xt_set_program_args(int32_t argc, char **argv);
xt_value xt_import_meta(xt_value name);
xt_value xt_import_meta_object(int32_t argc, xt_value *argv);
/* -- build metadata -------------------------------------------------------- */
/* `main` stamps the compiler identity before the module body runs. */
void xt_set_build_info(const char *version, size_t version_length, const char *target, size_t target_length);
xt_value xt_build_info(void);
extern int32_t xt_program_argc;
extern char **xt_program_argv;

/* -- arrays --------------------------------------------------------------- */
xt_value xt_array_new(int32_t count, xt_value *items);
/** The shared `Array.prototype` array. */
xt_value xt_array_prototype(void);
xt_value xt_array_get(xt_value arr, xt_value index);
xt_value xt_array_set(xt_value arr, xt_value index, xt_value value);
xt_value xt_array_push(xt_value arr, xt_value value);
xt_value xt_array_length(xt_value arr);
xt_value xt_array_spread(xt_value target, xt_value source);
int32_t xt_array_size(xt_value value);
xt_value *xt_array_items(xt_value value);

/* `for...of` iteration: dispatch over arrays, strings, Maps and Sets. */
xt_value xt_iter_length(xt_value value);
xt_value xt_iter_value(xt_value value, xt_value index);

/* -- generic member access ------------------------------------------------ */
xt_value xt_get(xt_value target, xt_value key);
/** Interned shape/offset inline cache for a property read. `cache` points at
 * two zero-initialised i64 words owned by the generated code. */
xt_value xt_get_ic(xt_value target, xt_value key, int64_t *cache);
xt_value xt_set(xt_value target, xt_value key, xt_value value);
/** `obj[key]` read with an element fast path: typed arrays and plain arrays are
 * answered without the general dispatch, everything else goes to `xt_get_ic`. */
xt_value xt_get_element(xt_value target, xt_value key, int64_t *cache);
/** `obj[key] = value` with the same element fast path. */
xt_value xt_set_element(xt_value target, xt_value key, xt_value value);
/* Materialise a first-class runtime method value (`arr.map`) as an unbound
 * closure that expects the receiver through `this`. Returns `XT_UNDEFINED` when
 * `name` is not a method of `target`, so it can be used as a property fallback. */
xt_value xt_method_value(xt_value target, xt_value name);

/* -- boxes (used for captured variables) ---------------------------------- */
xt_value xt_box_new(xt_value value);
xt_value xt_box_get(xt_value box);
xt_value xt_box_set(xt_value box, xt_value value);
xt_value xt_is_nullish(xt_value value);

/* -- exceptions / output -------------------------------------------------- */
void xt_throw(xt_value v);
/**
 * Report an exception that a host-owned callback boundary caught. With a host
 * handler installed (the GUI engine) the handler decides how to surface it;
 * otherwise this prints like `xt_throw` and exits.
 */
typedef void (*xt_uncaught_exception_handler)(xt_value error);
void xt_set_uncaught_exception_handler(xt_uncaught_exception_handler handler);
void xt_uncaught_exception(xt_value error);
/** Allocate and push a `try` frame; the returned pointer is the `setjmp` buffer. */
void *xt_try_enter(void);
xt_value xt_try_exception(void *frame);
void xt_try_leave(void *frame);
/**
 * JavaScript-level shadow stack. Generated code pushes `(name, file, line)` on
 * function entry and pops before returning; `Error` construction walks it to
 * build `.stack`, and a fatal native signal dumps it. The strings are static
 * module data, so the runtime never owns them.
 */
void xt_stack_push(const char *name, const char *file, int32_t line);
void xt_stack_pop(void);
/** Set the innermost frame's line (called just before `new Error(...)`). */
void xt_stack_set_line(int32_t line);

/** Milliseconds since the program's time origin — the clock behind
 * `performance.now()` and the timestamp an animation-frame callback receives. */
double xt_monotonic_ms(void);
void xt_console_log(int32_t argc, xt_value *argv);
void xt_console_info(int32_t argc, xt_value *argv);
void xt_console_warn(int32_t argc, xt_value *argv);
void xt_console_error(int32_t argc, xt_value *argv);
xt_value xt_console_dir(int32_t argc, xt_value *argv);
xt_value xt_console_trace(int32_t argc, xt_value *argv);
xt_value xt_console_assert(int32_t argc, xt_value *argv);
xt_value xt_console_count(int32_t argc, xt_value *argv);
xt_value xt_console_count_reset(int32_t argc, xt_value *argv);
xt_value xt_console_group(int32_t argc, xt_value *argv);
xt_value xt_console_group_end(int32_t argc, xt_value *argv);
xt_value xt_console_table(int32_t argc, xt_value *argv);
xt_value xt_console_time(int32_t argc, xt_value *argv);
xt_value xt_console_time_end(int32_t argc, xt_value *argv);
xt_value xt_console_time_log(int32_t argc, xt_value *argv);
/** The global `console` object: one cached object whose methods are closures,
 * so `const log = console.log` / `console.error.bind(console)` work. */
xt_value xt_console_object(int32_t argc, xt_value *argv);
void xt_print(xt_value v);
void xt_println(xt_value v);

/* -- diagnostics ---------------------------------------------------------- */
size_t xt_heap_bytes(void);
size_t xt_heap_allocations(void);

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

#ifdef __cplusplus
}
#endif

#endif /* xbintsc_RUNTIME_H */



