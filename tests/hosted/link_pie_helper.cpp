// A helper for the position-independent image (PHASE 10.2f).
//
// `oskel_pie_base` asks `dl_iterate_phdr` for the entry whose name is empty --
// the main object -- and returns its `dlpi_addr`, which is the base the loader
// chose: zero for a fixed-address image, a random page-aligned address for a
// PIE.
//
// The three exported helpers answer `int`, the C type the Oskel FFI maps to
// `int` (32-bit, sign-extended), so each one narrows the address deliberately:
// the booleans cannot overflow, and `oskel_pie_page` reports the page number
// modulo 2^20 -- enough entropy to tell two ASLR placements apart and always
// positive.
#include <link.h>

#include <cstddef>

static int findMain(struct dl_phdr_info* info, size_t, void* data) {
  if (info->dlpi_name == nullptr || info->dlpi_name[0] == '\0') {
    *static_cast<unsigned long*>(data) = static_cast<unsigned long>(info->dlpi_addr);
    return 1;
  }
  return 0;
}

static unsigned long mainBase() {
  unsigned long base = 0;
  dl_iterate_phdr(findMain, &base);
  return base;
}

extern "C" int oskel_pie_is_pie() { return mainBase() != 0 ? 1 : 0; }

extern "C" int oskel_pie_aligned() { return mainBase() % 4096 == 0 ? 1 : 0; }

extern "C" int oskel_pie_page() { return static_cast<int>((mainBase() >> 12) & 0xFFFFF); }

static long counter = 0;

extern "C" long oskel_pie_counter() { return ++counter; }

// A pointer the compiler has to write into `.data`, which is an `R_X86_64_64`
// the image cannot store: only the loader knows the base it will add. Reading it
// proves the `R_X86_64_RELATIVE` entry the linker records for that word is what
// the loader resolves. The pointer is exported because a `static` one is folded
// into a direct rip-relative access, and then there is no relocation at all.
static int slot = 42;
int* oskel_pie_slot_pointer = &slot;

extern "C" int oskel_pie_pointer_value() { return *oskel_pie_slot_pointer; }
