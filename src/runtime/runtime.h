#pragma once

#include <cstdint>
#include <cstdlib>
#include <string>
#include <utility>
#include <vector>

#include "core/errors.h"
#include "core/value.h"
#include "frontend/lexer.h"
#include "platform.h"

/**
 * Engine interface shared by the AST interpreter and the bytecode VM.
 *
 * Everything the standard library needs from the engine goes through this
 * class, so a builtin such as `map`, `filter` or `sort` can invoke an Oskel
 * function without knowing whether the caller is the interpreter or the VM.
 *
 * The per-type semantics (indexing, members, operators) live in `ops.h`; this
 * class only declares the hooks that need engine state (globals, call stack,
 * error reporting).
 */
class Runtime {
 public:
  explicit Runtime(Platform& platform) : platform_(&platform) {}
  virtual ~Runtime() = default;

  /**
   * The host boundary: nothing below this class may call libc or `<iostream>`
   * directly. The dev engine injects `platformPosix()`; the freestanding
   * runtime injects its own implementation.
   */
  Platform& platform() const { return *platform_; }

  /**
   * Calls `callee` with `args`.
   *
   * @param callee the function, method or builtin to invoke
   * @param args the arguments; the callee owns them once the call starts
   * @param line source line for an error the call raises
   * @param col source column for an error the call raises
   * @return the value the call produced, nil when it produced none
   * @raises RuntimeError when the callee is not callable or its body fails
   */
  virtual Value call(const Value& callee, std::vector<Value> args, int line, int col) = 0;

  /**
   * Binds a name in the global scope.
   *
   * @param name the name to bind
   * @param value the value to store
   * @param isImmutable true for a `const`, which a later assignment rejects
   */
  virtual void defineGlobal(const std::string& name, Value value, bool isImmutable = false) = 0;

  /**
   * Throws a `RuntimeError`, defaulting the position to the current expression
   * when `line`/`col` are 0.
   *
   * Non-virtual on purpose: compilers only honour `[[noreturn]]` on direct
   * calls, so every `fail()` call site is known not to return. The actual
   * throwing is delegated to the virtual `raise()`.
   *
   * @param message the text the error carries
   * @param line source line, 0 for the current expression
   * @param col source column, 0 for the current expression
   */
  [[noreturn]] void fail(const std::string& message, int line = 0, int col = 0) const {
    raise(message, line, col);
    std::abort();  // unreachable: `raise()` must throw
  }

  /** Engine-specific error reporting. Must throw and never return. */
  virtual void raise(const std::string& message, int line, int col) const = 0;

  /**
   * A member write can replace a method, which invalidates any bound-method
   * cache an engine keeps (the VM caches one per receiver and name).
   */
  virtual void invalidateBoundMethods() {}
  /**
   * A map's contents changed. The VM drops its "did you mean" namespace index,
   * which describes the global tables; an engine without that diagnostic
   * ignores it. Called on the map write path, so an override must be cheap.
   */
  virtual void noteMapMutation() {}
  /** Reads `object[index]`, dispatching on the container type. */
  virtual Value indexGet(const Value& object, const Value& index, int line, int col) = 0;
  /** Writes `object[index] = value`, dispatching on the container type. */
  virtual void indexSet(const Value& object, const Value& index, Value value, int line, int col) = 0;
  /**
   * Reads `object.name`.
   *
   * A method read as a value answers a closure bound to the receiver; a call
   * whose callee is the member read is fused by the compiler instead.
   */
  virtual Value memberGet(const Value& object, const std::string& name, int line, int col) = 0;
  /** Writes `object.name = value`, copying a shared method table first. */
  virtual void memberSet(const Value& object, const std::string& name, Value value, int line, int col) = 0;
  /** Applies a binary operator, including the mixed-type promotion. */
  virtual Value binary(Tok op, const Value& left, const Value& right, int line, int col) = 0;
  /** The ordering `left < right`; every comparison operator is derived from
   * it. */
  virtual bool lessThan(const Value& left, const Value& right, int line, int col) = 0;

  /**
   * Starts `callee(args)` on a new OS thread.
   *
   * The VM backs the thread surface with real `std::thread`s; an engine without
   * a thread runtime reports the feature instead of pretending. The default
   * implementations keep the interface honest for any other `Runtime` subclass.
   *
   * @param callee the function the worker runs
   * @param args its arguments, copied into the worker
   * @return the worker's id
   */
  virtual std::int64_t threadStart(const Value& callee, std::vector<Value> args) {
    (void)callee;
    (void)args;
    fail("threads are not available in this engine");
  }
  /**
   * Waits for a worker and takes its result.
   *
   * @param id a handle from `threadStart`
   * @return the value the worker returned
   */
  virtual Value threadJoin(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }
  /** True while the worker has not finished. */
  virtual bool threadIsAlive(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }
  /** Offers the CPU to another thread; the scheduler decides whether it moves. */
  virtual void threadYield() {}
  /** Parks the calling thread for `ms` milliseconds. */
  virtual void threadSleep(std::int64_t ms) {
    (void)ms;
    fail("threads are not available in this engine");
  }
  /** The calling thread's id, 0 for the main thread. */
  virtual std::int64_t threadCurrentId() { return 0; }
  /** Creates a non-recursive mutex and answers its handle. */
  virtual std::int64_t mutexCreate() { fail("threads are not available in this engine"); }
  /** Blocks until the mutex is held. Never recursive: a second lock deadlocks. */
  virtual void mutexLock(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }
  /** Releases a mutex this thread holds. */
  virtual void mutexUnlock(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }
  /**
   * Creates a channel and answers its handle.
   *
   * @param capacity the number of queued values before `send` parks, 0 for an
   * unbounded channel
   */
  virtual std::int64_t channelCreate(std::int64_t capacity) {
    (void)capacity;
    fail("threads are not available in this engine");
  }
  /** Queues `value`, parking while a bounded channel is full. */
  virtual void channelSend(std::int64_t id, Value value) {
    (void)id;
    (void)value;
    fail("threads are not available in this engine");
  }
  /**
   * Takes the next queued value, parking while the channel is empty.
   *
   * @return the value, or an error value once a closed channel has drained
   */
  virtual Value channelReceive(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }
  /** Refuses further sends; a receive keeps draining what is queued. */
  virtual void channelClose(std::int64_t id) {
    (void)id;
    fail("threads are not available in this engine");
  }

  /**
   * Binds a host function as a global.
   *
   * @param name the name the program calls
   * @param fn the function `CALL` reaches
   */
  void addNative(const std::string& name, NativeFn fn) {
    defineGlobal(name, makeNative(name, std::move(fn)));
  }

  /**
   * Keeps a host object alive for the engine's lifetime.
   *
   * A C callback stub can be stored by C and invoked later (an `atexit`
   * handler), so it must not be released when the `extern "C"` call that
   * registered it returns (BACKLOG §6 item 27).
   *
   * @param object the handle to keep alive
   */
  template <typename T>
  void retainHostObject(Ref<T> object) {
    hostObjects_.push_back(Ref<RefCounted>::retaining(object.get()));
  }

  std::string sourceName;
  std::vector<std::string> scriptArgs;
  /** The debug stack, innermost frame first, as a `RuntimeError` carries it. */
  std::vector<Frame> stack;
  /**
   * Runaway-recursion backstop. Interpreted calls keep their frames on the
   * heap, so this is not a C++ stack limit: 100000 leaves room for real
   * recursive programs while still stopping an infinite one.
   */
  int maxDepth = 100000;
  int depth = 0;
  int currentLine = 1;
  int currentCol = 1;

 protected:
  /**
   * Derived engines that do not bring their own `Platform` get the development
   * implementation.
   */
  Runtime() : platform_(&platformPosix()) {}

 private:
  Platform* platform_ = nullptr;
  std::vector<Ref<RefCounted>> hostObjects_;
};
