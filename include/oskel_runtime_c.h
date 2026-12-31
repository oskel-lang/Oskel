#ifndef OSKEL_RUNTIME_C_H
#define OSKEL_RUNTIME_C_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/**
 * The embeddable engine: compile a program and run it on the VM, behind a C
 * ABI.
 *
 * `oskel_frontend_c.h` exposes the front end -- check, format, complete -- and
 * carries no interpreter, which is why `oskelc` can link it. This header is the
 * other half: a host that is not the command line (an app, a test harness, a
 * service) compiles a program and runs it without a second `main` and without
 * a process of its own. The exit codes are the CLI's, so a host can report a
 * failure the way `oskel` does.
 *
 * The session is not thread-safe and one session runs one program at a time;
 * a host that runs two programs at once creates two sessions. Globals persist
 * across `oskel_session_run` calls on one session (the REPL's semantics), so a
 * host that wants a fresh program creates a fresh session.
 *
 * Version 1. A signature change bumps `OSKEL_RUNTIME_C_ABI`; adding a function
 * or a field at the end of `oskel_session_options` does not.
 */
#define OSKEL_RUNTIME_C_ABI 1

/**
 * Receives program output.
 *
 * `bytes` is not NUL-terminated and is only valid for the duration of the call,
 * so a host that keeps it copies it. A host that passes no sink gets the
 * process's own streams, which is what a command-line tool wants.
 */
typedef void (*oskel_write_fn)(void* user, const char* bytes, size_t length);

/** An opaque session: one engine, its globals and its roots. */
typedef struct oskel_session oskel_session;

/**
 * How a session resolves imports and where its output goes.
 *
 * Every string is copied when the session is created, so the caller may free
 * them as soon as `oskel_session_new` returns.
 */
typedef struct oskel_session_options {
  /**
   * Where a project import (`import myapp.utils;`) is looked up. NULL means
   * the directory of the file named by `name` in `oskel_session_run`, or the
   * working directory for a program with no file.
   */
  const char* module_root;
  /**
   * The `std/` directory. NULL means `$OSKEL_STDLIB` and then the layout
   * beside the running executable, which is what a checkout and an installed
   * package both satisfy. A host that ships the standard library inside its
   * own bundle (an APK) passes the path it extracted it to.
   */
  const char* stdlib_dir;
  /** The installed-packages root. NULL means `$OSKEL_PACKAGES` and then the user's. */
  const char* packages_dir;
  /** The name imports resolve against; NULL means `oskel`. */
  const char* argv0;
  /** `args()` as the program sees it, without the program name. */
  const char* const* args;
  size_t argc;
  /** Program output. NULL keeps it on the process's stdout. */
  oskel_write_fn write_out;
  /** Diagnostics: compile errors, warnings and a runtime error's text. */
  oskel_write_fn write_err;
  /** Passed back to both sinks unchanged. */
  void* user;
} oskel_session_options;

/**
 * Creates a session.
 *
 * @param options the roots and the sinks; every field may be zero, which
 *                gives the command line's own defaults
 * @return the session, or NULL when `options` is NULL or the engine cannot
 *         allocate one
 */
oskel_session* oskel_session_new(const oskel_session_options* options);

/**
 * Destroys a session and everything it holds. A NULL session is a no-op.
 *
 * A C callback the program stored is released with it: a host that must keep
 * one alive past the program's end (an `atexit` handler) keeps the session
 * alive too.
 */
void oskel_session_free(oskel_session* session);

/**
 * Compiles `source` and runs it.
 *
 * A compile error and a runtime error are reported through `write_err` with
 * the CLI's own text (the snippet and the caret included) and answered as a
 * status; nothing calls `exit()`.
 *
 * @param source the program text; not NUL-terminated, `length` bytes
 * @param length the program's length in bytes
 * @param name the name diagnostics use, usually a file path; NULL or empty
 *             means `<embedded>`
 * @return 0 on success, 65 for a compile error, 70 for a runtime error, 64 for
 *         a bad argument, or the code the program passed to `exit()`
 */
int oskel_session_run(oskel_session* session, const char* source, size_t length, const char* name);

/**
 * The engine version this library was built from, as a static string.
 *
 * It is `include/version.h`'s value, so a host can report it without a second
 * copy of the number.
 */
const char* oskel_runtime_c_version(void);

#ifdef __cplusplus
} /* extern "C" */
#endif

#endif /* OSKEL_RUNTIME_C_H */
