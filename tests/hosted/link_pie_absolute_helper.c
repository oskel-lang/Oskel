/* A `-fno-pie` object, for the refusal a position-independent image owes it: a
 * small-code-model address is a 32-bit immediate (`movl $sym, %eax`, an
 * `R_X86_64_32`), and no loader can add a base to a field that wide. The linker
 * has to report that by name instead of writing an address it cannot re-base. */
int oskel_pie_absolute_slot = 3;

int oskel_pie_absolute_address(void) { return (int)(long)&oskel_pie_absolute_slot; }
