/* Call a Sail function that internally constructs a struct and reads
 * its fields, returning a simple int. Avoids any C-side struct layout
 * questions.
 */
#include <stdio.h>
#include <stdlib.h>

extern long long __sail_state_size(void);
extern __int128 zdefault_sum(void *state);

int main(void) {
  void *state = calloc(1, (size_t)__sail_state_size());
  __int128 s = zdefault_sum(state);
  free(state);
  if (s != 147) {
    printf("FAIL: default_sum() = %lld (expected 147)\n", (long long)s);
    return 1;
  }
  printf("default_sum=%lld\n", (long long)s);
  return 0;
}
