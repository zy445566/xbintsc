/*
 * xbintsc runtime ABI — calling convention, closures and functions.
 *
 * Included by `rt.h`. This is the shape of every compiled function and the
 * helpers generated code uses to build closures, call them with a `this`
 * binding, construct instances and chain prototypes. The variable cells that
 * closure capture allocates live here too.
 */

#ifndef XT_RT_FUNCTIONS_H
#define XT_RT_FUNCTIONS_H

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

/* -- boxes (used for captured variables) ---------------------------------- */
xt_value xt_box_new(xt_value value);
xt_value xt_box_get(xt_value box);
xt_value xt_box_set(xt_value box, xt_value value);

#endif /* XT_RT_FUNCTIONS_H */
