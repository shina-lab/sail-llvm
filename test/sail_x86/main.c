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
extern uint8_t SegCache[]; /* [6 x { i64, i32, i4, i1, i64, i1, i1, i1, i1 }],
                              32 bytes per slot. seg_limit is i32 at offset 8.
                              seg_present is i1 at offset 24. */

/* Set every segment cache entry to a permissive real-mode default
 * (limit = 0xFFFFFFFF, present = 1, base = 0). Without this, the
 * SegCache global zero-init from sail_register_init leaves
 * seg_limit = 0, and any memory access via write_mem_ref /
 * read_mem_ref throws #GP at the check_seg_limit gate. */
static void seg_cache_real_mode_init(void) {
  for (int i = 0; i < 6; i++) {
    uint8_t *slot = &SegCache[i * 32];
    /* offset 0..7: seg_base = 0 */
    memset(slot + 0, 0, 8);
    /* offset 8..11: seg_limit = 0xFFFFFFFF */
    *(uint32_t *)(slot + 8) = 0xFFFFFFFFu;
    /* offset 24: seg_present = 1 */
    slot[24] = 1;
  }
}

int main(int argc, char **argv) {
  sail_x86_host_init();
  sail_register_init();
  enable_features_all();
  seg_cache_real_mode_init();
  /* Pre-set BX so the memory-store at the start of the smoke
   * program lands in a known scratch slot well past the program
   * itself. The subsequent ALU trail clobbers BL but leaves BH
   * (and therefore the high byte of BX) alone, so the address
   * stays in the 0x40xx range no matter what BL ends up as. */
  GPR[3] = 0x4000;
  /* Pre-set SP so PUSH/POP have a sensible stack. */
  GPR[4] = 0x6000;

  /* Park a small program at 0x1000 that exercises ALU imm8 ops,
   * MODRM reg-to-reg MOV/ADD, a memory store via MODRM, plus a
   * 5-iteration counted loop using DEC + JNZ to test EFLAGS-driven
   * conditional branches. BX is pre-set to 0x4000 so the memory
   * store lands in a known scratch slot:
   *   b0 42      mov al, 0x42        ; AL = 0x42 (memory marker)
   *   88 07      mov [bx], al        ; mem[0x4000] = 0x42 (MODRM mem)
   *   b0 10      mov al, 0x10        ; AL = 0x10
   *   04 05      add al, 0x05        ; AL = 0x15
   *   2c 03      sub al, 0x03        ; AL = 0x12
   *   24 0f      and al, 0x0f        ; AL = 0x02
   *   0c 80      or  al, 0x80        ; AL = 0x82
   *   34 80      xor al, 0x80        ; AL = 0x02
   *   88 c3      mov bl, al          ; BL = 0x02 (MODRM)
   *   00 c3      add bl, al          ; BL = 0x04 (MODRM ADD)
   *   50         push ax             ; push AX (low byte = AL = 0x02)
   *   40         inc ax              ; AX = 0x03 (16-bit reg op via 40+r)
   *   40         inc ax              ; AX = 0x04
   *   b0 ff      mov al, 0xff        ; clobber AL
   *   58         pop ax              ; restore AL = 0x02 from stack
   *   b0 00      mov al, 0x00        ; AL = 0
   *   b3 05      mov bl, 0x05        ; BL = 5 (loop counter)
   * loop:
   *   04 01      add al, 0x01        ; AL++
   *   fe cb      dec bl              ; BL--
   *   75 fa      jnz loop            ; loop while BL != 0
   *   90 ...     NOPs
   *   f4         hlt
   * Final: AL = 5 (incremented 5 times), BL = 0.
   */
  uint8_t *ram = sail_x86_host_ram();
  static const uint8_t prog[] = {
      0xb0, 0x42, 0x88, 0x07, 0xb0, 0x10, 0x04, 0x05, 0x2c, 0x03, 0x24, 0x0f,
      0x0c, 0x80, 0x34, 0x80, 0x88, 0xc3, 0x00, 0xc3, 0x50, 0x40, 0x40, 0xb0,
      0xff, 0x58, 0xb0, 0x00, 0xb3, 0x05, 0x04, 0x01, 0xfe, 0xcb, 0x75, 0xfa,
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
         "AL=0x%lx, BL=0x%lx, mem[0x4000]=0x%x\n",
         ran, (unsigned long)start_rip, (unsigned long)end_rip,
         (long)(end_rip - start_rip), (long)system_state,
         (unsigned long)(GPR[0] & 0xff), (unsigned long)(GPR[3] & 0xff),
         ram[0x4000]);
  return 0;
}
