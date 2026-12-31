// Drives `include/oskel_runtime_c.h` from C.
//
// Three things are checked that no C++ fixture can: the header compiles as C,
// the shared library links from a consumer that never sees a C++ type, and the
// statuses are the command line's -- 0, 65 for a compile error, 70 for a
// runtime error, and whatever `exit()` asked for. Output is checked through the
// sinks, because a host that embeds the engine has no console to read.
#include <stdio.h>
#include <string.h>

#include "oskel_runtime_c.h"

static char g_out[4096];
static size_t g_outLen;
static char g_err[8192];
static size_t g_errLen;
static int g_failures;

static void append(char* buffer, size_t* length, size_t capacity, const char* bytes, size_t count) {
  if (*length + count >= capacity) return;
  memcpy(buffer + *length, bytes, count);
  *length += count;
  buffer[*length] = '\0';
}

static void onOut(void* user, const char* bytes, size_t length) {
  (void)user;
  append(g_out, &g_outLen, sizeof g_out, bytes, length);
}

static void onErr(void* user, const char* bytes, size_t length) {
  (void)user;
  append(g_err, &g_errLen, sizeof g_err, bytes, length);
}

static void reset(void) {
  g_out[0] = '\0';
  g_outLen = 0;
  g_err[0] = '\0';
  g_errLen = 0;
}

static void expect(int condition, const char* what) {
  if (!condition) {
    printf("fail: %s\n", what);
    ++g_failures;
  }
}

static int run(oskel_session* session, const char* source) {
  return oskel_session_run(session, source, strlen(source), "run_c_test.oskl");
}

int main(void) {
  oskel_session_options options;
  memset(&options, 0, sizeof options);
  options.write_out = onOut;
  options.write_err = onErr;
  options.argv0 = "run_c_test";

  oskel_session* session = oskel_session_new(&options);
  expect(session != NULL, "a session is created");
  if (session == NULL) return 1;

  reset();
  expect(run(session, "print(1 + 2);") == 0, "a program exits 0");
  expect(strcmp(g_out, "3\n") == 0, "print reaches the output sink");
  expect(g_outLen == 2, "nothing else reaches the output sink");

  reset();
  expect(run(session, "let x = ;") == 65, "a compile error exits 65");
  expect(strstr(g_err, "run_c_test.oskl") != NULL, "the compile error names the file");
  expect(g_outLen == 0, "a compile error writes nothing to the program's output");

  reset();
  expect(run(session, "panic(\"boom\");") == 70, "a runtime error exits 70");
  expect(strstr(g_err, "boom") != NULL, "the runtime error carries the message");

  reset();
  expect(run(session, "exit(3);") == 3, "exit(n) answers n");
  expect(run(session, "print(\"after\");") == 0, "the session survives exit()");
  expect(strcmp(g_out, "after\n") == 0, "the next run's output is the only output");

  reset();
  expect(run(session, "var shared = 41;") == 0, "a global is assigned");
  expect(run(session, "print(shared + 1);") == 0, "a global is read back");
  expect(strcmp(g_out, "42\n") == 0, "globals persist across runs");

  reset();
  expect(run(session, "import std.math;\nprint(math.abs(-2));") == 0, "an import resolves");
  expect(strcmp(g_out, "2\n") == 0, "the standard library runs");

  expect(oskel_runtime_c_version() != NULL && oskel_runtime_c_version()[0] != '\0',
         "the version is reported");
  expect(oskel_session_run(NULL, "print(1);", 8, "x") == 64, "a null session is 64");
  oskel_session_free(NULL);
  oskel_session_free(session);

  if (g_failures != 0) {
    printf("%d check(s) failed\n", g_failures);
    return 1;
  }
  return 0;
}
