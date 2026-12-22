#include "tls_runtime.h"

#include <cstdlib>
#include <filesystem>
#include <mutex>
#include <string>
#include <system_error>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#else
#include <dlfcn.h>
#include <unistd.h>
#endif

#ifdef __APPLE__
#include <mach-o/dyld.h>
#endif

namespace oskel::tls {
namespace {

namespace fs = std::filesystem;

std::string joinPath(const std::string& directory, const std::string& name) {
  if (directory.empty()) return name;
  const char last = directory.back();
  if (last == '/' || last == '\\') return directory + name;
  return directory + "/" + name;
}

std::string executableDirectory() {
#ifdef _WIN32
  char buffer[MAX_PATH];
  const DWORD length = GetModuleFileNameA(nullptr, buffer, MAX_PATH);
  if (length > 0 && length < MAX_PATH) {
    return fs::path(std::string(buffer, length)).parent_path().string();
  }
#elif defined(__APPLE__)
  uint32_t size = 0;
  _NSGetExecutablePath(nullptr, &size);
  std::vector<char> buffer(size + 1);
  if (_NSGetExecutablePath(buffer.data(), &size) == 0) {
    std::error_code error;
    fs::path resolved = fs::weakly_canonical(buffer.data(), error);
    return (error ? fs::path(buffer.data()) : resolved).parent_path().string();
  }
#else
  char buffer[4096];
  const ssize_t length = readlink("/proc/self/exe", buffer, sizeof(buffer) - 1);
  if (length > 0) {
    return fs::path(std::string(buffer, static_cast<std::size_t>(length))).parent_path().string();
  }
#endif
  return {};
}

bool isRegularFile(const std::string& path) {
  std::error_code error;
  return fs::is_regular_file(path, error);
}

std::vector<std::string> candidateDirectories() {
  std::vector<std::string> directories;
  auto add = [&directories](const std::string& directory) {
    if (directory.empty()) return;
    for (const std::string& existing : directories) {
      if (existing == directory) return;
    }
    directories.push_back(directory);
  };
  if (const char* explicitDir = std::getenv("OSKEL_TLS_LIBDIR")) add(explicitDir);
  const std::string executable = executableDirectory();
  if (!executable.empty()) {
    add(joinPath(joinPath(executable, ".."), "lib/oskel/tls"));
    add(joinPath(executable, "lib/oskel/tls"));
#ifdef _WIN32
    add(executable);
#endif
  }
#ifdef OSKEL_TLS_LIBDIR_BUILD
  add(OSKEL_TLS_LIBDIR_BUILD);
#endif
  return directories;
}

// OpenSSL names its shared objects differently on every platform
// (`libssl.so.3`, `libssl.3.dylib`, `libssl-3-x64.dll`). Match the prefix
// instead of guessing the version suffix, the same way `ui_runtime` does.
std::string findPrefixed(const std::string& directory, const std::string& prefix) {
  std::error_code error;
  fs::directory_iterator iterator(directory, error);
  if (error) return {};
  for (const fs::directory_entry& entry : iterator) {
    const std::string file = entry.path().filename().string();
    if (file.rfind(prefix, 0) != 0) continue;
    if (!isRegularFile(entry.path().string())) continue;
#if defined(_WIN32)
    if (file.size() < 4 || file.substr(file.size() - 4) != ".dll") continue;
#elif defined(__APPLE__)
    if (file.size() < 6 || file.substr(file.size() - 6) != ".dylib") continue;
#else
    if (file.find(".so") == std::string::npos) continue;
    // A development symlink is a link input, not a runtime dependency.
    if (file.find(".so.") == std::string::npos && file != "libssl.so" && file != "libcrypto.so" &&
        file != "liboskel_tls.so") {
      continue;
    }
#endif
    return entry.path().string();
  }
  return {};
}

std::string findRuntime(const std::vector<std::string>& directories, const std::string& prefix) {
  for (const std::string& directory : directories) {
    const std::string found = findPrefixed(directory, prefix);
    if (!found.empty()) return found;
  }
  return {};
}

std::string findBridge(const std::vector<std::string>& directories) {
#if defined(_WIN32)
  return findRuntime(directories, "oskel_tls");
#else
  return findRuntime(directories, "liboskel_tls.");
#endif
}

std::mutex& preloadMutex() {
  static std::mutex mutex;
  return mutex;
}

bool& preloadAttempted() {
  static bool attempted = false;
  return attempted;
}

bool& preloadSucceeded() {
  static bool succeeded = false;
  return succeeded;
}

bool openLibrary(const std::string& path) {
#ifdef _WIN32
  // The bridge statically links OpenSSL in a release and depends on its DLLs in
  // a development build. Windows resolves a dependent DLL from the executable
  // and PATH, not from the loaded module's own directory, so the bundle
  // directory has to be the search directory for the duration of the load.
  const std::filesystem::path parent = std::filesystem::path(path).parent_path();
  if (!parent.empty()) SetDllDirectoryA(parent.string().c_str());
  HMODULE module = LoadLibraryA(path.c_str());
  if (!parent.empty()) SetDllDirectoryA(nullptr);
  return module != nullptr;
#else
  return dlopen(path.c_str(), RTLD_NOW | RTLD_GLOBAL) != nullptr;
#endif
}

}  // namespace

bool isTlsSymbol(const std::string& name) { return name.rfind("oskel_tls_", 0) == 0; }

std::string libraryDirectory() {
  const std::vector<std::string> directories = candidateDirectories();
  // The bridge's own directory is the one a hosted image records as an rpath
  // and the one its dependent OpenSSL libraries sit beside; prefer it over a
  // directory that happens to carry OpenSSL but no bridge.
  for (const std::string& directory : directories) {
    if (!findBridge({directory}).empty()) return directory;
  }
  for (const std::string& directory : directories) {
    if (!findRuntime({directory}, "libssl").empty() ||
        !findRuntime({directory}, "libcrypto").empty() ||
        !findRuntime({directory}, "ssl").empty() || !findRuntime({directory}, "crypto").empty()) {
      return directory;
    }
  }
  return directories.empty() ? std::string() : directories.front();
}

std::string runtimeLibraryPath() { return findBridge(candidateDirectories()); }

std::string linkLibraryPath() {
  const std::vector<std::string> directories = candidateDirectories();
  for (const std::string& directory : directories) {
    std::error_code error;
    fs::directory_iterator iterator(directory, error);
    if (error) continue;
    std::string runtime;
    for (const fs::directory_entry& entry : iterator) {
      const std::string file = entry.path().filename().string();
      // A Windows import library is what the host linker consumes; the DLL is
      // only a fallback for a MinGW tree that has no `.lib` beside it.
      if (file == "oskel_tls.lib" || file == "liboskel_tls.dll.a") {
        return entry.path().string();
      }
      if (file.rfind("liboskel_tls.", 0) == 0) {
#ifdef _WIN32
        if (file.find(".dll") != std::string::npos) {
          runtime = entry.path().string();
          continue;
        }
#endif
        return entry.path().string();
      }
      if (file == "oskel_tls.dll") runtime = entry.path().string();
    }
    if (!runtime.empty()) return runtime;
  }
  return {};
}

std::vector<std::string> runtimeLibraries() {
  std::vector<std::string> libraries;
  const std::vector<std::string> directories = candidateDirectories();
  auto add = [&libraries](const std::string& path) {
    if (path.empty()) return;
    for (const std::string& existing : libraries) {
      if (existing == path) return;
    }
    libraries.push_back(path);
  };
  add(findRuntime(directories, "libcrypto"));
  add(findRuntime(directories, "crypto"));
  add(findRuntime(directories, "libssl"));
  add(findRuntime(directories, "ssl"));
  add(findBridge(directories));
  return libraries;
}

bool preloadLibraries() {
  std::lock_guard<std::mutex> lock(preloadMutex());
  if (preloadAttempted()) return preloadSucceeded();
  preloadAttempted() = true;
  const std::vector<std::string> directories = candidateDirectories();
  // OpenSSL must be present before the bridge: `libssl` imports `libcrypto`,
  // and the Windows DLL and macOS install names resolve more reliably when
  // the dependency is already in the process.
  for (const char* prefix : {"libcrypto", "crypto", "libssl", "ssl"}) {
    const std::string path = findRuntime(directories, prefix);
    if (!path.empty()) openLibrary(path);
  }
  const std::string bridge = findBridge(directories);
  if (bridge.empty()) return false;
  preloadSucceeded() = openLibrary(bridge);
  return preloadSucceeded();
}

}  // namespace oskel::tls
