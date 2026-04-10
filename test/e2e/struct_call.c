/* Call a Sail function that internally constructs a struct and reads
 * its fields, returning a simple int. Avoids any C-side struct layout
 * questions.
 */
#include <stdio.h>
#include <stdlib.h>

/* Sail functions now take a per-instance ModelState pointer as their
 * first argument. The codegen layer emits __sail_state_size() so the
 * harness can allocate a fresh state without knowing its layout. */
extern long long __sail_state_size(void);
extern long zdefault_sum(void *state);

int main(void) {
  void *state = calloc(1, (size_t)__sail_state_size());
  long s = zdefault_sum(state);
  free(state);
  if (s != 147) {
    printf("FAIL: default_sum() = %ld (expected 147)\n", s);
    return 1;
  }
  printf("default_sum=%ld\n", s);
  return 0;
}
