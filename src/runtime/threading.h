#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>

#include "core/value.h"

/**
 * The number of live worker threads, not counting the main thread.
 *
 * The cycle collector uses it to stay quiescent while workers can still mutate
 * the heap, and the globals table is locked only while it is non-zero. The
 * counter lives in `core/gc.cpp` so `oskelc`, which links the front end without
 * the runtime, still resolves it.
 */
std::size_t runtimeThreadCount();
/** Called before a worker's `std::thread` exists. */
void runtimeThreadStarted();
/** Called after the worker has stopped touching the runtime. */
void runtimeThreadFinished();

/**
 * The OS-thread runtime for the development VM.
 *
 * Threads share the VM's heap and global table. The VM itself is forked per
 * worker, so each thread has its own registers and frames while the values it
 * reads and writes are shared. `Mutex` and `Channel` are the language-level
 * synchronization points; the atomic refcount in `value.h` makes moving a
 * value across a thread boundary safe.
 *
 * Ids are 1-based and come from one counter, so a handle from one surface is
 * never mistaken for another.
 */
class ThreadManager {
 public:
  /** What a worker runs; the call already carries its arguments. */
  using Body = std::function<Value()>;

  ThreadManager() = default;
  ~ThreadManager();
  ThreadManager(const ThreadManager&) = delete;
  ThreadManager& operator=(const ThreadManager&) = delete;

  /**
   * Starts `body` on a new thread.
   *
   * @param body the work the worker runs
   * @return the worker's id
   */
  std::int64_t start(Body body);
  /**
   * Waits for a worker and takes its result.
   *
   * The record is erased after `std::thread::join`, so a second join of the
   * same id answers an error value.
   */
  Value join(std::int64_t id);
  /** True while the worker has not finished. */
  bool isAlive(std::int64_t id);

  /** Creates a non-recursive mutex and answers its handle. */
  std::int64_t createMutex();
  /** Blocks until the mutex is held. */
  void lockMutex(std::int64_t id);
  /** Releases a mutex this thread holds. */
  void unlockMutex(std::int64_t id);

  /**
   * Creates a channel.
   *
   * @param capacity the number of queued values before `send` parks, 0 for an
   * unbounded channel
   */
  std::int64_t createChannel(std::int64_t capacity);
  /** Queues `value`, parking while a bounded channel is full. */
  void sendChannel(std::int64_t id, Value value);
  /**
   * Takes the next queued value, parking while the channel is empty.
   *
   * @return the value, or an error value once a closed channel has drained
   */
  Value receiveChannel(std::int64_t id);
  /** Refuses further sends; a receive keeps draining what is queued. */
  void closeChannel(std::int64_t id);

 private:
  struct Record {
    std::thread thread;
    std::mutex mutex;
    std::condition_variable cv;
    bool done = false;
    bool joined = false;
    Value result;
  };

  struct ChannelState {
    std::mutex mutex;
    std::condition_variable cv;
    std::deque<Value> queue;
    std::size_t capacity = 0;
    bool closed = false;
  };

  std::mutex mutex_;
  std::unordered_map<std::int64_t, std::shared_ptr<Record>> threads_;
  std::unordered_map<std::int64_t, std::shared_ptr<std::mutex>> mutexes_;
  std::unordered_map<std::int64_t, std::shared_ptr<ChannelState>> channels_;
  std::int64_t nextId_ = 1;
};
