/* A C string the caller owns, so `cstrSource` has a real allocation to expose.
 * `strdup` is POSIX-only on MSVC (`_strdup`), so the helper allocates and
 * copies itself and stays portable to the three hosted runners. */
#include <stdlib.h>
#include <string.h>

char* oskel_dup_text(const char* text) {
  size_t bytes = strlen(text) + 1;
  char* copy = (char*)malloc(bytes);
  if (copy != NULL) memcpy(copy, text, bytes);
  return copy;
}

void oskel_free_text(void* text) { free(text); }
