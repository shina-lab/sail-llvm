/* Tiny C harness driving sailc-built sail-x86. Initialises the
 * register file, parks RIP in low ram, and runs a small fixed
 * number of step()s against the flat physical memory provided by
 * host_externals.c. This is the seed for the Phase 3 deliverable
 * (boot Linux on sail-x86); right now it just verifies that step()
 * runs end-to-end without crashing on an empty memory.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern void sail_register_init(void);
extern void enable_features_all(void);
extern void step(void);

extern void sail_x86_host_init(void);

extern uint64_t RIP;

int main(int argc, char **argv) {
  sail_x86_host_init();
  sail_register_init();
  enable_features_all();

  /* Park RIP somewhere in low ram. Empty memory decodes as
   * `add [eax],al` (00 00), which exercises the fetch path, the
   * decoder, the ALU, and the memory writeback. */
  RIP = 0;

  long max_steps = (argc > 1) ? atol(argv[1]) : 4;
  for (long i = 0; i < max_steps; i++) {
    step();
  }
  printf("ran %ld steps, final RIP=0x%lx\n", max_steps, (unsigned long)RIP);
  return 0;
}
