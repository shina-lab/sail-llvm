#include "sail_rt.h"

#include <stdlib.h>
#include <string.h>

/* Optional: weakly-defined register initializer that the SIR builder
 * emits when any `register R : T = e` declaration appears. The
 * default no-op definition lets us link programs that don't declare
 * any initialized registers. Takes the per-instance state pointer
 * because the strong (sailc-emitted) version writes through it. */
__attribute__((weak)) void sail_register_init(void *state) { (void)state; }

/* Weak default for __sail_state_size(). The codegen layer always
 * emits a strong definition; this fallback exists only so the
 * runtime library links cleanly when built in isolation. We use a
 * function rather than a `const` global because clang would
 * otherwise constant-fold the weak default's value at the call site
 * inside this same translation unit, hiding the strong sailc value
 * even though the linker resolves the symbol address correctly. */
__attribute__((weak)) long long __sail_state_size(void) { return 1; }

int main(void) {
  long long sz = __sail_state_size();
  void *state = calloc(1, (size_t)sz);
  if (!state)
    return 1;
  sail_register_init(state);
  sail_main(state);
  free(state);
  return 0;
}
