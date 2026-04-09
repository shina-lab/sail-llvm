/* Sail-x86 PM-entry smoke test. Drives the same sail_x86.o that the
 * realmode smoke test links, but parks a real-mode → 32-bit protected
 * mode transition program at low ram and verifies that step() walks
 * the GDT, validates the descriptor, jumps into the 32-bit code
 * segment, and executes a 32-bit MOV imm32 instruction.
 *
 * This locks in three landmarks at once:
 *   - constructor-arg side-band catches (so #GP from
 *     validate_far_jmp_cs would surface as fault_pending instead of
 *     silently spinning)
 *   - the slice/concat fix (so read_descriptor walks to the right
 *     GDT byte offset for non-zero selectors)
 *   - the actual JMP far / load_segment_register / mode-update path
 *
 * Reaches into ModelState through sailc-emitted byte-offset
 * accessors (see test/sail_x86/main.c for the rationale).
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

extern long long __sail_off_RIP(void);
extern long long __sail_off_fault_pending(void);
extern long long __sail_off_fault_vector(void);
extern long long __sail_off_fault_error_code(void);
extern long long __sail_off_system_state(void);
extern long long __sail_off_GPR(void);
extern long long __sail_off_SegCache(void);
extern long long __sail_off_cur_mode(void);

static inline void *reg_ptr(void *state, long long off) {
  return (void *)((char *)state + off);
}

/* Permissive real-mode default for every segment cache entry —
 * matches main.c. Without this, sail_register_init leaves
 * seg_limit = 0 and the very first memory access faults. */
static void seg_init(void *state) {
  uint8_t *seg_cache = reg_ptr(state, __sail_off_SegCache());
  for (int i = 0; i < 6; i++) {
    uint8_t *s = &seg_cache[i * 32];
    memset(s, 0, 8);
    *(uint32_t *)(s + 8) = 0xFFFFFFFFu;
    s[24] = 1;
  }
}

int main(void) {
  void *state = calloc(1, (size_t)__sail_state_size());
  if (!state) { fprintf(stderr, "state alloc failed\n"); return 1; }

  sail_x86_host_init();
  sail_register_init(state);
  enable_features_all(state);
  seg_init(state);

  uint64_t *gpr = (uint64_t *)reg_ptr(state, __sail_off_GPR());
  uint64_t *rip = (uint64_t *)reg_ptr(state, __sail_off_RIP());
  uint8_t  *fault_pending = (uint8_t *)reg_ptr(state, __sail_off_fault_pending());
  int64_t  *fault_vector = (int64_t *)reg_ptr(state, __sail_off_fault_vector());
  uint32_t *fault_error_code =
      (uint32_t *)reg_ptr(state, __sail_off_fault_error_code());
  int64_t  *system_state = (int64_t *)reg_ptr(state, __sail_off_system_state());
  int64_t  *cur_mode = (int64_t *)reg_ptr(state, __sail_off_cur_mode());

  uint8_t *ram = sail_x86_host_ram();

  /* GDT at 0x2000:
   *   0x00: null
   *   0x08: 32-bit code (D=1, G=1, base=0, limit=4GB, type=0x9A)
   *   0x10: 32-bit data (D=1, G=1, base=0, limit=4GB, type=0x92)
   * Flag byte 0xCF = G=1 D=1 L=0 AVL=0 limit_hi=0xF. */
  memset(ram + 0x2000, 0, 24);
  ram[0x2008] = 0xff; ram[0x2009] = 0xff;
  ram[0x200a] = 0;    ram[0x200b] = 0;
  ram[0x200c] = 0;    ram[0x200d] = 0x9a;
  ram[0x200e] = 0xcf; ram[0x200f] = 0;
  ram[0x2010] = 0xff; ram[0x2011] = 0xff;
  ram[0x2012] = 0;    ram[0x2013] = 0;
  ram[0x2014] = 0;    ram[0x2015] = 0x92;
  ram[0x2016] = 0xcf; ram[0x2017] = 0;

  /* GDTR pseudo-descriptor at 0x4000: limit=0x17 base=0x00002000. */
  ram[0x4000] = 0x17; ram[0x4001] = 0;
  ram[0x4002] = 0;    ram[0x4003] = 0x20;
  ram[0x4004] = 0;    ram[0x4005] = 0;
  gpr[3] = 0x4000;

  /* Real-mode preamble at 0x1000:
   *   lgdt [bx]                       0F 01 17
   *   mov  ax, cr0                    0F 20 C0
   *   or   ax, 1                      83 C8 01
   *   mov  cr0, ax                    0F 22 C0
   *   jmp far 0x0008:0x00001100       66 EA 00 11 00 00 08 00
   * The 66h prefix forces the offset to 32 bits so the jump can
   * land outside the bottom 64KB once we're in 32-bit PM. */
  static const uint8_t prog[] = {
      0x0f, 0x01, 0x17,
      0x0f, 0x20, 0xc0,
      0x83, 0xc8, 0x01,
      0x0f, 0x22, 0xc0,
      0x66, 0xea, 0x00, 0x11, 0x00, 0x00, 0x08, 0x00,
  };
  for (unsigned i = 0; i < sizeof(prog); i++)
    ram[0x1000 + i] = prog[i];

  /* 32-bit PM target at 0x1100:
   *   mov ebx, 0x12345678             BB 78 56 34 12     (5 bytes)
   *   hlt                             F4
   * In 32-bit code (CS.D=1) BB+rd is mov r32,imm32 — five total
   * bytes including the opcode, vs the three-byte 16-bit form. */
  static const uint8_t prog32[] = {0xbb, 0x78, 0x56, 0x34, 0x12, 0xf4};
  for (unsigned i = 0; i < sizeof(prog32); i++)
    ram[0x1100 + i] = prog32[i];

  *rip = 0x1000;
  for (int i = 0; i < 30; i++) {
    step(state);
    if (*fault_pending) {
      fprintf(stderr, "fault vec=%ld err=0x%x at step %d RIP=0x%lx\n",
              (long)*fault_vector, (unsigned)*fault_error_code, i,
              (unsigned long)*rip);
      free(state);
      return 1;
    }
    if (*system_state)
      break;
  }
  printf("mode=%ld EBX=0x%lx system_state=%ld\n",
         (long)*cur_mode, (unsigned long)(gpr[3] & 0xffffffff),
         (long)*system_state);
  free(state);
  return 0;
}
