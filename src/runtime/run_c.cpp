// The embeddable engine behind a C ABI (`include/oskel_runtime_c.h`).
//
// This is the runtime half of the tooling seam: `oskel_frontend_c.h` exposes
// the compiler, this exposes the compiler *and* the VM, so a host that is not
// the command line runs a program without a second `main`. It lives beside the
// VM rather than in `src/frontend/` because it is the only thing here that
// needs `registerBuiltins`, and `oskelc` must stay interpreter-free.
#include "oskel_runtime_c.h"

#include <cstdint>
#include <exception>
#include <string>
#include <utility>
#include <vector>

#include "core/errors.h"
#include "frontend/check.h"
#include "frontend/diagnostic.h"
#include "frontend/module_resolver.h"
#include "platform.h"
#include "runtime/builtins.h"
#include "version.h"
#include "vm.h"

namespace {

// A program's `exit(n)` ends the program, not the process: a host that embeds
// the engine outlives the session. `Platform::exit` documents that an
// implementation may throw instead of returning, which is exactly this.
struct SessionExit {
  int code;
};

// Forwards the host contract unchanged except for the two output channels,
// which go to the session's sinks. `print` and the diagnostics already reach
// the platform -- `Runtime::platform().write` and `Platform::writeErr` -- so
// capturing them needs no change to a builtin, and a host that passes no sink
// keeps the process's own streams.
class SinkPlatform final : public Platform {
 public:
  SinkPlatform(Platform& host, oskel_write_fn out, oskel_write_fn err, void* user)
      : host_(host), out_(out), err_(err), user_(user) {}

  void write(int fd, const char* data, std::size_t length) override {
    if (fd == kStdout && out_ != nullptr) {
      out_(user_, data, length);
      return;
    }
    if (fd == kStderr && err_ != nullptr) {
      err_(user_, data, length);
      return;
    }
    host_.write(fd, data, length);
  }

  void writeErr(const char* data, std::size_t length) override {
    if (err_ != nullptr) {
      err_(user_, data, length);
      return;
    }
    host_.writeErr(data, length);
  }

  void flush(int fd) override {
    if ((fd == kStdout && out_ != nullptr) || (fd == kStderr && err_ != nullptr)) return;
    host_.flush(fd);
  }

  std::size_t read(int fd, char* buffer, std::size_t length) override {
    return host_.read(fd, buffer, length);
  }

  int open(const char* path, OpenMode mode, unsigned permission = 0644) override {
    return host_.open(path, mode, permission);
  }

  void close(int fd) override { host_.close(fd); }

  bool seek(int fd, std::int64_t offset, SeekOrigin origin) override {
    return host_.seek(fd, offset, origin);
  }

  std::int64_t tell(int fd) override { return host_.tell(fd); }

  int waitReadable(const std::int64_t* fds, std::size_t count, int timeoutMs,
                   std::int64_t* ready) override {
    return host_.waitReadable(fds, count, timeoutMs, ready);
  }

  bool remove(const char* path) override { return host_.remove(path); }
  bool rename(const char* from, const char* to) override { return host_.rename(from, to); }
  bool makeDirectory(const char* path) override { return host_.makeDirectory(path); }
  bool removeDirectory(const char* path) override { return host_.removeDirectory(path); }

  bool fileStat(const char* path, FileInfo& out) override { return host_.fileStat(path, out); }

  bool listDirectory(const char* path, DirectoryVisitor visit, void* user) override {
    return host_.listDirectory(path, visit, user);
  }

  bool currentDirectory(char* buffer, std::size_t size) override {
    return host_.currentDirectory(buffer, size);
  }

  bool changeDirectory(const char* path) override { return host_.changeDirectory(path); }

  [[noreturn]] void exit(int code) override { throw SessionExit{code}; }

  void* alloc(std::size_t size, std::size_t alignment) override {
    return host_.alloc(size, alignment);
  }

  void dealloc(void* pointer) override { host_.dealloc(pointer); }

  void* lookupSymbol(const char* name) override { return host_.lookupSymbol(name); }
  void* openLibrary(const char* path) override { return host_.openLibrary(path); }

  void* lookupInLibrary(void* handle, const char* name) override {
    return host_.lookupInLibrary(handle, name);
  }

  const char* libraryError() override { return host_.libraryError(); }

  std::uint64_t physicalMemory() const override { return host_.physicalMemory(); }

  bool secureRandom(void* buffer, std::size_t length) override {
    return host_.secureRandom(buffer, length);
  }

 private:
  Platform& host_;
  oskel_write_fn out_;
  oskel_write_fn err_;
  void* user_;
};

std::string copyOrEmpty(const char* text) {
  return text != nullptr ? std::string(text) : std::string();
}

void writeText(Platform& platform, const std::string& text) {
  platform.writeErr(text.data(), text.size());
}

}  // namespace

struct oskel_session {
  explicit oskel_session(const oskel_session_options& options)
      : platform(platformPosix(), options.write_out, options.write_err, options.user),
        vm(platform),
        moduleRoot(copyOrEmpty(options.module_root)),
        stdlibDir(copyOrEmpty(options.stdlib_dir)),
        packagesRoot(copyOrEmpty(options.packages_dir)),
        argv0(options.argv0 != nullptr && *options.argv0 != '\0' ? options.argv0 : "oskel") {
    scriptArgs.reserve(options.argc);
    for (std::size_t i = 0; i < options.argc; ++i) {
      const char* arg = options.args != nullptr ? options.args[i] : nullptr;
      scriptArgs.push_back(copyOrEmpty(arg));
    }
    vm.sourceName = "<embedded>";
    vm.scriptArgs = scriptArgs;
    // The JIT emits x86-64 machine code into a mapping it makes executable,
    // which an embedded host may not allow (Android's W^X). The interpreter is
    // the portable answer, and a host that wants the JIT runs the command line.
    vm.setJitEnabled(false);
    registerBuiltins(vm);
  }

  SinkPlatform platform;
  VM vm;
  std::string moduleRoot;
  std::string stdlibDir;
  std::string packagesRoot;
  std::string argv0;
  std::vector<std::string> scriptArgs;
};

oskel_session* oskel_session_new(const oskel_session_options* options) {
  if (options == nullptr) return nullptr;
  try {
    return new oskel_session(*options);
  } catch (...) {
    // A C ABI never lets an exception cross it, and a host cannot do anything
    // with one: a session that cannot be built is a null pointer.
    return nullptr;
  }
}

void oskel_session_free(oskel_session* session) {
  try {
    delete session;
  } catch (...) {
    // The destructor releases the VM's globals and closures; a failure there
    // must not propagate into the host's C frame either.
  }
}

int oskel_session_run(oskel_session* session, const char* source, size_t length, const char* name) {
  if (session == nullptr || (source == nullptr && length != 0)) return 64;
  const std::string text = source != nullptr ? std::string(source, length) : std::string();
  const std::string fileName =
      name != nullptr && *name != '\0' ? std::string(name) : std::string("<embedded>");
  const ModuleResolver resolver =
      resolverWithRoots(fileName, session->moduleRoot, session->stdlibDir, session->packagesRoot,
                        session->argv0, hostPlatformName());
  try {
    const CompileCheck checked = checkProgramWithResolver(text, fileName, resolver);
    for (const Warning& warning : checked.warnings) {
      printCompileWarning(fileName, text, warning, session->platform);
    }
    if (!checked.ok) {
      printCompileError(fileName, text, checked.error, session->platform);
      return 65;
    }
    session->vm.sourceName = fileName;
    session->vm.run(checked.bytecode);
    return 0;
  } catch (const SessionExit& request) {
    return request.code;
  } catch (const RuntimeError& error) {
    printRuntimeError(fileName, text, error, session->platform);
    return 70;
  } catch (const CompileError& error) {
    printCompileError(fileName, text, error, session->platform);
    return 65;
  } catch (const std::exception& error) {
    writeText(session->platform, "oskel: " + fileName + ": " + error.what() + "\n");
    return 70;
  } catch (...) {
    writeText(session->platform, "oskel: " + fileName + ": internal error\n");
    return 70;
  }
}

const char* oskel_runtime_c_version(void) { return OSKEL_VERSION; }
