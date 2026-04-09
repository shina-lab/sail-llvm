/* C implementation of narrow_add for the val_type_override test.
 * Takes two 16-bit values (passed as the native type the .o uses)
 * and returns their sum. In --emit-obj mode (the default for e2e
 * tests), user externs are stateless — no state pointer. */
#include <stdint.h>
int16_t narrow_add(int16_t a, int16_t b) {
  return a + b;
}
