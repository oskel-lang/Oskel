#pragma once

#include <string>
#include <vector>

// Locates and loads the native TLS bridge the standard library ships with.
//
// `std/internal/tls.oskl` binds `oskel_tls_*`, and the bridge itself links
// OpenSSL. A normal Oskel installation carries the bridge -- and the OpenSSL
// shared objects it needs -- under `lib/oskel/tls`; neither the VM nor
// `oskel build` asks the user to install OpenSSL or set LD_LIBRARY_PATH.
//
// The directory is chosen in this order:
//
//   1. `$OSKEL_TLS_LIBDIR`
//   2. `<exe>/../lib/oskel/tls` (installed prefix)
//   3. `<exe>/lib/oskel/tls` and `<exe>` (Windows layout)
//   4. the build directory CMake baked in (`OSKEL_TLS_LIBDIR_BUILD`)
namespace oskel::tls {

// True for a symbol the bundled TLS bridge exports.
bool isTlsSymbol(const std::string& name);

// The first existing bundle directory, or an empty string when none exists.
std::string libraryDirectory();

// Path to a loadable bridge, or an empty string when the bundle lacks it.
std::string runtimeLibraryPath();

// Path a hosted link can pass to the C toolchain, or an empty string.
std::string linkLibraryPath();

// Every runtime file the bundle needs, in load order (`crypto`, `ssl`, the
// bridge). Empty when the bundle is absent. A Windows installation copies
// these beside the image; a POSIX one records the directory as an rpath.
std::vector<std::string> runtimeLibraries();

// Loads the bundled OpenSSL objects and the bridge once, in dependency order.
// Safe to call repeatedly. Returns true when the bridge loaded.
bool preloadLibraries();

}  // namespace oskel::tls
