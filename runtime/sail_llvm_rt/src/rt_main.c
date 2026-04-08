#include "sail_rt.h"

/* Optional: weakly-defined register initializer that the SIR builder
 * emits when any `register R : T = e` declaration appears. The
 * default no-op definition lets us link programs that don't declare
 * any initialized registers. */
__attribute__((weak)) void sail_register_init(void) {}

int main(void) {
  sail_register_init();
  sail_main();
  return 0;
}
