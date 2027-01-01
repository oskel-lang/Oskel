// Opens an `export fn` library at run time and calls its entry points.
//
// The own linker writes a shared library but not the import library a C
// toolchain links against (`/IMPLIB:` on Windows, `libfoo.so`'s link-time
// symlink elsewhere), so the caller here resolves the two entry points it
// needs itself: `LoadLibraryA`/`GetProcAddress` on Windows, `dlopen`/`dlsym`
// on POSIX. That is also the contract a language without a C toolchain can
// keep -- the library is a file, and the names in its export table are what a
// host looks up.
#include <stdio.h>

#if defined(_WIN32)
#include <windows.h>
typedef HMODULE Module;
#else
#include <dlfcn.h>
typedef void* Module;
#endif

typedef void (*InitFn)(void);
typedef int (*AddFn)(int, int);
typedef double (*ScaleFn)(double, double);
typedef int (*PositiveFn)(int);

static Module openLibrary(const char* path) {
#if defined(_WIN32)
  return LoadLibraryA(path);
#else
  return dlopen(path, RTLD_NOW);
#endif
}

static void* findSymbol(Module module, const char* name) {
#if defined(_WIN32)
  return (void*)GetProcAddress(module, name);
#else
  return dlsym(module, name);
#endif
}

int main(int argc, char** argv) {
  if (argc < 2) {
    printf("usage: %s <library>\n", argv[0]);
    return 2;
  }
  Module module = openLibrary(argv[1]);
  if (module == NULL) {
    printf("cannot open '%s'\n", argv[1]);
    return 1;
  }
  InitFn init = (InitFn)findSymbol(module, "oskel_module_init");
  AddFn add = (AddFn)findSymbol(module, "add");
  ScaleFn scale = (ScaleFn)findSymbol(module, "scale");
  PositiveFn isPositive = (PositiveFn)findSymbol(module, "isPositive");
  if (init == NULL || add == NULL || scale == NULL || isPositive == NULL) {
    printf("the library does not export every entry point\n");
    return 1;
  }
  init();
  const int sum = add(2, 3);
  const double product = scale(2.5, 4.0);
  const int positive = isPositive(7);
  const int negative = isPositive(-7);
  if (sum != 5 || product != 10.0 || positive != 1 || negative != 0) {
    printf("the library answered %d %.1f %d %d\n", sum, product, positive, negative);
    return 1;
  }
  printf("export_fn library ok\n");
  return 0;
}
