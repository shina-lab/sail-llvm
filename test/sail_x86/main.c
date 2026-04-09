/* Tiny C harness driving sailc-built sail-x86. Initialises the
 * register file, parks RIP in low ram, and runs a small fixed
 * number of step()s against the flat physical memory provided by
 * host_externals.c. This is the seed for the Phase 3 deliverable
 * (boot Linux on sail-x86); right now it just verifies that step()
 * runs end-to-end without crashing on an empty memory.
 *
 * Phase 1 of the OCaml-Sail-compatible C++ wrapper work moved
 * every Sail function and register off of LLVM module-level
 * globals and into a per-instance ModelState struct passed as the
 * first argument. This harness still uses a plain C harness path
 * (not the C++ class wrapper — that's Phase 3+) by reaching into
 * ModelState through `__sail_off_<regname>()` byte-offset
 * accessors that sailc emits next to the .o. The accessors keep
 * the harness decoupled from the .o's internal layout: the same
 * scheme works for scalar registers (RIP), array registers (GPR),
 * and aggregate-typed registers (SegCache) without us having to
 * spell out the C++ field types here.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

extern long long __sail_state_size(void);
extern void sail_register_init(void *state);
extern void enable_features_all(void *state);
extern void step(void *state);

extern void sail_x86_host_init(void);
extern uint8_t *sail_x86_host_ram(void);
extern int sail_x86_host_trace;

/* Per-register byte-offset accessors emitted by sailc. We cache
 * the values once at startup so the per-step register accesses
 * are simple pointer arithmetic against the state buffer. */
extern long long __sail_off_RIP(void);
extern long long __sail_off_fault_pending(void);
extern long long __sail_off_fault_vector(void);
extern long long __sail_off_system_state(void);
extern long long __sail_off_GPR(void);
extern long long __sail_off_SegCache(void);

/* Compact byte-pointer view of a register inside ModelState. */
static inline void *reg_ptr(void *state, long long off) {
  return (void *)((char *)state + off);
}

/* Set every segment cache entry to a permissive real-mode default
 * (limit = 0xFFFFFFFF, present = 1, base = 0). Without this, the
 * SegCache zero-init left over from sail_register_init leaves
 * seg_limit = 0, and any memory access via write_mem_ref /
 * read_mem_ref throws #GP at the check_seg_limit gate. */
static void seg_cache_real_mode_init(void *state) {
  uint8_t *seg_cache = reg_ptr(state, __sail_off_SegCache());
  for (int i = 0; i < 6; i++) {
    uint8_t *slot = &seg_cache[i * 32];
    /* offset 0..7: seg_base = 0 */
    memset(slot + 0, 0, 8);
    /* offset 8..11: seg_limit = 0xFFFFFFFF */
    *(uint32_t *)(slot + 8) = 0xFFFFFFFFu;
    /* offset 24: seg_present = 1 */
    slot[24] = 1;
  }
}

int main(int argc, char **argv) {
  void *state = calloc(1, (size_t)__sail_state_size());
  if (!state) { fprintf(stderr, "state alloc failed\n"); return 1; }

  sail_x86_host_init();
  sail_register_init(state);
  enable_features_all(state);
  seg_cache_real_mode_init(state);

  uint64_t *gpr = (uint64_t *)reg_ptr(state, __sail_off_GPR());
  uint64_t *rip = (uint64_t *)reg_ptr(state, __sail_off_RIP());
  uint8_t  *fault_pending = (uint8_t *)reg_ptr(state, __sail_off_fault_pending());
  int64_t  *fault_vector = (int64_t *)reg_ptr(state, __sail_off_fault_vector());
  int64_t  *system_state = (int64_t *)reg_ptr(state, __sail_off_system_state());

  /* Pre-set BX so the memory-store at the start of the smoke
   * program lands in a known scratch slot well past the program
   * itself. The subsequent ALU trail clobbers BL but leaves BH
   * (and therefore the high byte of BX) alone, so the address
   * stays in the 0x40xx range no matter what BL ends up as. */
  gpr[3] = 0x4000;
  /* Pre-set SP so PUSH/POP have a sensible stack. */
  gpr[4] = 0x6000;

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
  *rip = 0x1000;

  if (getenv("SAIL_X86_TRACE"))
    sail_x86_host_trace = 1;
  long max_steps = (argc > 1) ? atol(argv[1]) : 4;
  uint64_t start_rip = *rip;
  long ran = 0;
  for (long i = 0; i < max_steps; i++) {
    uint64_t before = *rip;
    step(state);
    ran++;
    if (*fault_pending) {
      fprintf(stderr, "step %ld: fault vec=%ld at RIP=0x%lx (was 0x%lx)\n", i,
              (long)*fault_vector, (unsigned long)*rip, (unsigned long)before);
      break;
    }
  }
  uint64_t end_rip = *rip;
  printf("ran %ld steps, RIP 0x%lx -> 0x%lx (+%ld), system_state=%ld, "
         "AL=0x%lx, BL=0x%lx, mem[0x4000]=0x%x\n",
         ran, (unsigned long)start_rip, (unsigned long)end_rip,
         (long)(end_rip - start_rip), (long)*system_state,
         (unsigned long)(gpr[0] & 0xff), (unsigned long)(gpr[3] & 0xff),
         ram[0x4000]);
  free(state);
  return 0;
}
