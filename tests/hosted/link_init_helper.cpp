// A C-ABI helper with a static constructor and destructor for PHASE 10.2c.
//
// The constructor travels in `.init_array` and the destructor in `.fini_array`,
// which the dynamic loader runs before the entry point and after the program
// returns. `oskel_link_state_value` answers what the constructor wrote, so a
// link that drops the array (or never records the dynamic tags) prints 0 and
// the fixture's expected output catches it. The destructor writes its line
// straight to standard output and flushes, so its order against the program's
// own writes is exact rather than dependent on stdio buffering.
#include <cstdio>

extern "C" {
int oskel_link_state = 0;

void oskel_link_construct(void) { oskel_link_state = 7; }

int oskel_link_state_value(void) { return oskel_link_state; }

void oskel_link_finish(void) {
  std::fputs("fini\n", stdout);
  std::fflush(stdout);
}
}

// The pointers are constant-initialised, so this object carries no C++ runtime
// dependency: only the two arrays and the relocations that fill them.
__attribute__((section(".init_array"),
               used)) static void (*const oskel_link_init_entry)(void) = oskel_link_construct;

__attribute__((section(".fini_array"),
               used)) static void (*const oskel_link_fini_entry)(void) = oskel_link_finish;
