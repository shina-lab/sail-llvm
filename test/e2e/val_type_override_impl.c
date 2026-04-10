/* C implementation of znarrow_add for the val_type_override test.
 * All user externs receive a state pointer as their first argument. */
#include <stdint.h>
int16_t znarrow_add(void *state, int16_t a, int16_t b) {
  (void)state;
  return a + b;
}
