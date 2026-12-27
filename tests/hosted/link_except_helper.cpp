// A C++ helper that throws and catches, for PHASE 10.2e.
//
// A `throw` is the one shape that needs everything the own linker now emits at
// once: `.eh_frame` describes the frames, `.eh_frame_hdr` (behind
// `PT_GNU_EH_FRAME`) is what the unwinder searches, `.gcc_except_table` holds
// the landing pads and their type table, and `__gxx_personality_v0` comes from
// `libstdc++`. Drop any one of them and the throw either terminates the process
// or skips the handler, so the fixture asserts on the caught values.
#include <stdexcept>

// Two frames between the throw and the handler, so the unwinder has to walk
// more than one FDE, and a different return on each path.
static int inner(int value) {
  if (value > 0) throw std::runtime_error("boom");
  return 7;
}

static int middle(int value) { return inner(value) + 1; }

// `what()[0]` is 'b', so a handler that caught but read the wrong object fails.
extern "C" int oskel_except_catch(int value) {
  try {
    return middle(value);
  } catch (const std::exception& error) {
    return value + 100 + static_cast<int>(error.what()[0]);
  }
}

// A typed catch of a different type, to prove the LSDA's type table is what
// decides the arm rather than the first handler winning.
extern "C" int oskel_except_typed(int value) {
  try {
    return middle(value);
  } catch (const std::logic_error&) {
    return 1;
  } catch (const std::runtime_error&) {
    return 2;
  }
}

// A catch that rethrows, so a second pass over the same tables runs.
extern "C" int oskel_except_rethrow(int value) {
  int caught = 0;
  try {
    try {
      throw std::out_of_range("inner");
    } catch (const std::exception&) {
      caught = 1;
      throw;
    }
  } catch (const std::out_of_range&) {
    return caught * 10 + value;
  }
  return -1;
}
