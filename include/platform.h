#pragma once

#include <cstddef>
#include <cstdint>

/**
 * The host OS name, spelled exactly as the `platform()` builtin reports it.
 *
 * The module resolver uses the same name to pick a platform-specific module
 * variant, so the two cannot drift.
 */
const char* hostPlatformName();

/**
 * Host interface for the embeddable Oskel runtime.
 *
 * The runtime core (values, ops, the bytecode VM and the AOT runtime) must not
 * call libc directly. Everything that touches the outside world goes through
 * this interface, so the same runtime can run on:
 *
 *   - `PlatformPosix`        (dev engine: libc and the C++ standard library)
 *   - `PlatformFreestanding` (direct syscalls, no libc)
 *
 * The signatures are deliberately byte-oriented: no `std::string`, no
 * `<iostream>`, no allocation hidden behind a container. A freestanding
 * implementation can therefore satisfy them with an arena and raw fd numbers.
 * The hosted side converts its strings at the call site, which is cheap and
 * keeps the contract honest.
 */
class Platform {
 public:
  /** How `open` treats an existing file. */
  enum class OpenMode {
    Read,    // open an existing file for reading; fails if it does not exist
    Write,   // create or truncate for writing
    Append,  // create if needed and write at the end
  };

  /**
   * The subset of file metadata `std.fs.stat` exposes.
   *
   * `modified` is epoch seconds, the same unit as `time()`, so `std.datetime`
   * can format it without a second conversion.
   */
  struct FileInfo {
    std::uint64_t size = 0;
    std::int64_t modified = 0;
    bool isFile = false;
    bool isDirectory = false;
  };

  /**
   * Called once per entry by `listDirectory`.
   *
   * The name is a basename, not a path, and is only valid for the duration of
   * the call.
   */
  using DirectoryVisitor = void (*)(void* user, const char* name, bool isDirectory);

  /** What `seek`'s offset is relative to. */
  enum class SeekOrigin {
    Start,    // offset from the beginning of the file
    Current,  // offset from the current position
    End,      // offset from the end of the file (offset is usually <= 0)
  };

  /**
   * Sentinel returned by `open` on failure.
   *
   * Call sites compare against it instead of hardcoding -1, so a future ABI
   * with a different convention (or a mock platform) stays a one-line change.
   */
  static constexpr int kInvalidFd = -1;

  /**
   * Standard descriptors, so the VM, the runtime and the stdlib agree on which
   * fd carries diagnostics (`kStderr`) versus program output (`kStdout`)
   * without every call site hardcoding 1 and 2.
   */
  static constexpr int kStdin = 0;
  static constexpr int kStdout = 1;
  static constexpr int kStderr = 2;

  virtual ~Platform() = default;

  /**
   * Writes the whole buffer.
   *
   * It must not return short: partial writes are the implementation's problem
   * (retry, buffer, or fail loudly).
   */
  virtual void write(int fd, const char* data, std::size_t length) = 0;

  /**
   * The diagnostics channel, always fd 2.
   *
   * Kept separate from `write` so that `Runtime::fail` can never be redirected
   * by a program that reassigns its own stdout, and so the freestanding
   * implementation can route it to something other than the program's output
   * without a policy switch.
   */
  virtual void writeErr(const char* data, std::size_t length) = 0;

  /**
   * Pushes any buffered bytes for `fd` to the host.
   *
   * A platform that does not buffer (`PlatformPosix` forwards to libc, which
   * buffers on its own) makes this a no-op.
   */
  virtual void flush(int fd) = 0;

  /**
   * Reads up to `length` bytes.
   *
   * @return how many bytes were read; 0 means end of input (or a closed
   * descriptor), and the caller decides whether that is an error
   */
  virtual std::size_t read(int fd, char* buffer, std::size_t length) = 0;

  /**
   * Opens `path` and returns a descriptor.
   *
   * `Write` truncates. `permission` is the POSIX creation mode for a new file;
   * a host without POSIX permissions (Windows) keeps its own ACL and honours
   * only the write bit. The default keeps the historical 0644.
   *
   * @return the descriptor, or `kInvalidFd`
   */
  virtual int open(const char* path, OpenMode mode, unsigned permission = 0644) = 0;
  /** Closes a descriptor this platform opened. */
  virtual void close(int fd) = 0;

  /**
   * Moves the read/write offset.
   *
   * `offset` is signed so rewinding and backward seeks are expressible; the
   * freestanding implementation maps `SeekOrigin` to the Linux whence values
   * (0/1/2).
   *
   * @return false when the host rejects the seek
   */
  virtual bool seek(int fd, std::int64_t offset, SeekOrigin origin) = 0;
  /** The current offset, or -1 when the descriptor cannot report one. */
  virtual std::int64_t tell(int /*fd*/) { return -1; }

  /**
   * Blocks until at least one descriptor in `fds` is readable, or `timeoutMs`
   * elapses.
   *
   * -1 waits without a bound and 0 only polls. Writes the ready descriptors
   * into `ready` and returns how many. With `count == 0` it is a plain sleep,
   * which is the timer half of the async scheduler: nothing else can make a
   * task ready while the scheduler is parked, so the wait and the sleep are the
   * same call.
   *
   * A platform with no descriptor set returns -1 for `count > 0`, and the
   * caller turns that into a runtime error instead of pretending every
   * descriptor is ready. The base implementation is that "no descriptor set"
   * case; the dev engine's platform overrides it with a real poll.
   */
  virtual int waitReadable(const std::int64_t* /*fds*/, std::size_t count, int /*timeoutMs*/,
                           std::int64_t* /*ready*/) {
    return count == 0 ? 0 : -1;
  }

  /**
   * The filesystem operations behind `std.fs`.
   *
   * They are byte-oriented like the rest of the contract and return false
   * instead of throwing, so the caller can turn a host failure into a runtime
   * error that names the path. A platform that has no filesystem keeps the
   * defaults, which report every operation as unavailable.
   */
  virtual bool remove(const char*) { return false; }
  virtual bool rename(const char*, const char*) { return false; }
  virtual bool makeDirectory(const char*) { return false; }
  virtual bool removeDirectory(const char*) { return false; }
  virtual bool fileStat(const char*, FileInfo&) { return false; }
  virtual bool listDirectory(const char*, DirectoryVisitor, void*) { return false; }
  /**
   * Copies the current working directory into `buffer` (NUL-terminated).
   *
   * @return false when it does not fit; `changeDirectory` fails when the host
   * rejects the path
   */
  virtual bool currentDirectory(char*, std::size_t) { return false; }
  virtual bool changeDirectory(const char*) { return false; }

  /**
   * Terminates the process.
   *
   * A test implementation may throw instead of returning; either way it never
   * returns normally.
   */
  [[noreturn]] virtual void exit(int code) = 0;

  /**
   * Storage for the embedded runtime's arena.
   *
   * The hosted engine's collector still allocates through its own `makeRef`;
   * these are the freestanding arena's allocator, and they are part of the
   * contract so adding them later is not an interface break.
   */
  virtual void* alloc(std::size_t size, std::size_t alignment) = 0;
  virtual void dealloc(void* pointer) = 0;

  /**
   * Resolves a C symbol declared in an `extern "C"` block.
   *
   * The hosted engine answers with the address of the libc/host symbol; a
   * platform that cannot reach one (the freestanding AOT runtime, where extern
   * symbols are link-time relocations resolved by the static linker, not at run
   * time) returns nullptr. The caller turns nullptr into a clear runtime error,
   * so a program never silently calls a wrong address.
   */
  virtual void* lookupSymbol(const char* name) = 0;

  /**
   * Dynamic loading behind `dlopen`/`dlsym`.
   *
   * `openLibrary` opens a shared library by path; a null path means the running
   * process itself, whose symbols are what an `extern "C"` declaration can
   * already name. Both return nullptr on failure and leave the reason in
   * `libraryError`, which the caller turns into a runtime error naming the
   * library or the symbol.
   *
   * The defaults report "not available", which is the honest answer for a
   * platform with no loader: the freestanding AOT image resolves its C symbols
   * at link time, so there is nothing to open at run time.
   */
  virtual void* openLibrary(const char* /*path*/) { return nullptr; }
  virtual void* lookupInLibrary(void* /*handle*/, const char* /*name*/) { return nullptr; }
  virtual const char* libraryError() { return "dynamic loading is not available on this platform"; }

  /**
   * Total physical memory of the machine, in bytes, or 0 when it cannot be
   * determined.
   *
   * It is what the `memSize()` builtin returns in the hosted engine: the
   * analogue of `time()`, reading a property of the machine rather than of the
   * program. A platform with no view of the machine (the freestanding shim,
   * whose real value comes from the boot loader instead) returns 0, and
   * `memSize()` reports 0 rather than a wrong number.
   */
  virtual std::uint64_t physicalMemory() const = 0;

  /**
   * Fills `buffer` with `length` bytes from the operating system's
   * cryptographically secure generator.
   *
   * It backs the `randomBytes(n)` builtin (`std.crypto`), which is the only
   * source of key material, salts and nonces in the language. A platform with
   * no such source returns `false`, and the caller raises a runtime error
   * instead of handing the program predictable bytes.
   *
   * It is deliberately separate from `random()`/`seed()`, whose `mt19937_64`
   * stream is reproducible by contract (a seeded program prints the same
   * sequence on every engine). A reproducible generator is the wrong tool for
   * a secret, so the two never share an implementation.
   */
  virtual bool secureRandom(void* /*buffer*/, std::size_t /*length*/) { return false; }
};

/**
 * The development engine's implementation (libc and the C++ standard library
 * are allowed there).
 *
 * It is process-wide and stateless: no buffering of its own, `flush` forwards
 * to libc (a no-op for the descriptors libc already buffers). Callers that need
 * to capture output or simulate a host construct their own `Platform`.
 */
Platform& platformPosix();
