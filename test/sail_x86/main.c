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
extern uint8_t *sail_x86_host_ram(void);
extern int sail_x86_host_trace;

extern uint64_t RIP;
extern uint8_t fault_pending;
extern int64_t fault_vector;
extern int64_t system_state; /* SysRunning = 0, SysHalted = ... */
extern uint64_t GPR[16];

int main(int argc, char **argv) {
  sail_x86_host_init();
  sail_register_init();
  enable_features_all();

  /* Park a small ALU program at 0x1000 that exercises every
   * `OP AL, imm8` opcode, a MODRM-encoded reg-to-reg MOV, a
   * MODRM-encoded reg-to-reg ADD, plus a tail of NOPs and HLT:
   *   b0 10      mov al, 0x10        ; AL = 0x10
   *   04 05      add al, 0x05        ; AL = 0x15
   *   2c 03      sub al, 0x03        ; AL = 0x12
   *   24 0f      and al, 0x0f        ; AL = 0x02
   *   0c 80      or  al, 0x80        ; AL = 0x82
   *   34 80      xor al, 0x80        ; AL = 0x02
   *   88 c3      mov bl, al          ; BL = 0x02 (MODRM: mod=11 reg=AL rm=BL)
   *   00 c3      add bl, al          ; BL = 0x04 (MODRM: ADD r/m8, r8)
   *   90 90 ...  NOPs (filler)
   *   f4         hlt
   */
  uint8_t *ram = sail_x86_host_ram();
  static const uint8_t prog[] = {
      0xb0, 0x10, 0x04, 0x05, 0x2c, 0x03, 0x24, 0x0f,
      0x0c, 0x80, 0x34, 0x80, 0x88, 0xc3, 0x00, 0xc3,
  };
  for (size_t i = 0; i < sizeof(prog); i++)
    ram[0x1000 + i] = prog[i];
  for (size_t i = sizeof(prog); i < 64; i++)
    ram[0x1000 + i] = 0x90;
  ram[0x1000 + 64] = 0xf4; /* HLT */
  RIP = 0x1000;

  if (getenv("SAIL_X86_TRACE"))
    sail_x86_host_trace = 1;
  long max_steps = (argc > 1) ? atol(argv[1]) : 4;
  uint64_t start_rip = RIP;
  long ran = 0;
  for (long i = 0; i < max_steps; i++) {
    uint64_t before = RIP;
    step();
    ran++;
    if (fault_pending) {
      fprintf(stderr, "step %ld: fault vec=%ld at RIP=0x%lx (was 0x%lx)\n", i,
              (long)fault_vector, (unsigned long)RIP, (unsigned long)before);
      break;
    }
  }
  uint64_t end_rip = RIP;
  printf("ran %ld steps, RIP 0x%lx -> 0x%lx (+%ld), system_state=%ld, "
         "AL=0x%lx, BL=0x%lx\n",
         ran, (unsigned long)start_rip, (unsigned long)end_rip,
         (long)(end_rip - start_rip), (long)system_state,
         (unsigned long)(GPR[0] & 0xff), (unsigned long)(GPR[3] & 0xff));
  return 0;
}
