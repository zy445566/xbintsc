/*
 * xbintsc runtime ABI — the program: arguments, metadata and exit.
 *
 * Included by `rt.h`. The generated `main` stamps the program arguments and the
 * compiler identity before the module bodies run, so `process.argv`,
 * `import.meta` and `import.meta.build` can read them, and ends with
 * `xt_finish()` so `process.exitCode` / `process.exit(n)` reach the shell.
 */

#ifndef XT_RT_PROGRAM_H
#define XT_RT_PROGRAM_H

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

#endif /* XT_RT_PROGRAM_H */
