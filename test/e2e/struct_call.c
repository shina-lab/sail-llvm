/* Call a Sail function that internally constructs a struct and reads
 * its fields, returning a simple int. Avoids any C-side struct layout
 * questions.
 */
#include <stdio.h>

extern long default_sum(void);

int main(void) {
  long s = default_sum();
  if (s != 147) {
    printf("FAIL: default_sum() = %ld (expected 147)\n", s);
    return 1;
  }
  printf("default_sum=%ld\n", s);
  return 0;
}
