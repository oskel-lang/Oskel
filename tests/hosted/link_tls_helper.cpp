// A C-ABI helper whose state lives in thread-local storage, for PHASE 10.2c.
//
// `oskel_link_tls_read` reads a `.tdata` variable the loader copies out of the
// image, `oskel_link_tls_pair_sum` reads two more of them, and
// `oskel_link_tls_zero_value` reads a `.tbss` one that must start at zero. The
// three live at different offsets in the block, so a linker that maps every
// thread-local symbol at offset 0 aliases them and the sums disagree; a wrong
// `TPOFF` reads another thread's memory instead.
extern "C" {
__thread int oskel_link_tls_value = 41;
__thread int oskel_link_tls_pair[2] = {7, 9};
__thread long oskel_link_tls_zero;

int oskel_link_tls_read(void) { return oskel_link_tls_value; }

int oskel_link_tls_bump(void) { return ++oskel_link_tls_value; }

int oskel_link_tls_pair_sum(void) { return oskel_link_tls_pair[0] * 100 + oskel_link_tls_pair[1]; }

int oskel_link_tls_zero_value(void) { return static_cast<int>(oskel_link_tls_zero); }

void oskel_link_tls_zero_set(int value) { oskel_link_tls_zero = value; }
}
