// A `-fPIC` C++ helper with a thread-local, for the general-dynamic TLS model
// (PHASE 10.2f).
//
// `__thread` in a position-independent object is reached through
// `__tls_get_addr`: the object asks the GOT for a `{module, offset}` pair and
// lets the loader resolve it, because a `-fPIC` object cannot assume that its
// thread-local block sits at a fixed distance from the thread pointer. The
// executable is module 1 and knows the offsets, so the linker fills the pair;
// the call itself goes through the PLT to libc.
//
// The worker thread is what proves the model is real: it writes and reads its
// own copy of both variables, so a shared global (or a pair the linker got
// wrong) would let the main thread see 105 and 7 where it must see 42 and 0.
#include <pthread.h>

__thread long counter = 5;
__thread int zero;

static long workerValue = 0;

static void* workerBody(void*) {
  counter += 100;
  zero = 7;
  workerValue = counter;
  return nullptr;
}

extern "C" long oskel_gd_read() { return counter; }

extern "C" long oskel_gd_bump(long by) {
  counter += by;
  return counter;
}

extern "C" long oskel_gd_zero_read() { return zero; }

extern "C" void oskel_gd_zero_set(long value) { zero = static_cast<int>(value); }

// Runs the worker, joins it and answers what the worker's own copy held. The
// join is what makes the value a happens-before read of the worker's store.
extern "C" long oskel_gd_thread_bump() {
  pthread_t thread;
  if (pthread_create(&thread, nullptr, workerBody, nullptr) != 0) return -1;
  pthread_join(thread, nullptr);
  return workerValue;
}
