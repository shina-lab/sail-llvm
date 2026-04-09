/* Minimal host externals for sail-x86. Implements just enough of the
 * `__`-prefixed intrinsics that fetch_execute.sail's step() function
 * touches so that we can link a sailc-built sail-x86 binary and run
 * a few instructions against a flat physical-memory buffer. Anything
 * not implemented here is left to gen_stubs.sh's abort-on-call stub
 * (those are emitted as weak symbols, so the strong definitions in
 * this file win at link time).
 *
 * This is the seed for the Phase 3 deliverable (boot Linux on
 * sail-x86); the device emulation gets fleshed out incrementally
 * as the boot path exercises more intrinsics.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define RAM_BYTES (256ull * 1024 * 1024)
static uint8_t *ram;

void sail_x86_host_init(void) {
  if (ram) return;
  ram = (uint8_t *)calloc(1, RAM_BYTES);
  if (!ram) { fprintf(stderr, "host: ram alloc failed\n"); abort(); }
}

uint8_t *sail_x86_host_ram(void) { return ram; }
uint64_t sail_x86_host_ram_size(void) { return RAM_BYTES; }

/* ---- memory primitives -------------------------------------------- */

int sail_x86_host_trace = 0;
int64_t __read_mem(int64_t addr, int64_t nbits) {
  uint64_t a = (uint64_t)addr;
  int64_t nbytes = nbits / 8;
  if (sail_x86_host_trace)
    fprintf(stderr, "  __read_mem addr=0x%lx nbits=%ld\n",
            (unsigned long)a, (long)nbits);
  if (nbytes <= 0 || nbytes > 8) return 0;
  if (a + nbytes > RAM_BYTES) return 0;
  uint64_t v = 0;
  memcpy(&v, ram + a, nbytes);
  return (int64_t)v;
}

void __write_mem(int64_t addr, int64_t nbits, int64_t data) {
  uint64_t a = (uint64_t)addr;
  int64_t nbytes = nbits / 8;
  if (nbytes <= 0 || nbytes > 8) return;
  if (a + nbytes > RAM_BYTES) return;
  memcpy(ram + a, &data, nbytes);
}

int64_t __mem_read_crossing(int64_t addr, int64_t nbits, int64_t access) {
  (void)access;
  return __read_mem(addr, nbits);
}

void __mem_write_crossing(int64_t addr, int64_t nbits, int64_t data) {
  __write_mem(addr, nbits, data);
}

/* ---- TLB (no-op stubs) --------------------------------------------
 *
 * Sail signature is `__tlb_lookup : (qword, bool) -> option(qword)`,
 * which lowers to a `{i64 tag, [8 x i8] payload}` struct return at
 * the LLVM level. A void C function would leave the caller-saved
 * registers holding garbage that the IR interprets as the union —
 * sometimes hitting tag 0 (Some) and propagating a garbage payload
 * as a "cached" page-walked address. Always return None (tag = 1)
 * here so the page walker actually runs.
 *
 * The IR's caller passes the result slot via a hidden sret pointer
 * in rdi (LLVM's struct-return ABI for `{i64, [8 x i8]}`), so the
 * C signature has to take it as the first explicit argument. */
struct sail_option_qword { int64_t tag; uint8_t payload[8]; };

void __tlb_lookup(struct sail_option_qword *result,
                  int64_t linear, bool is_write) {
  (void)linear; (void)is_write;
  result->tag = 1; /* None */
  memset(result->payload, 0, sizeof result->payload);
}
void __tlb_insert(int64_t linear, int64_t paddr, bool is_write) {
  (void)linear; (void)paddr; (void)is_write;
}
void __tlb_flush(void) {}

/* ---- I/O ports (silent absorb) ------------------------------------- */

int8_t  __port_in8(int64_t port)  { (void)port; return -1; }
int16_t __port_in16(int64_t port) { (void)port; return -1; }
int32_t __port_in32(int64_t port) { (void)port; return -1; }
void __port_out8(int64_t port, int8_t v)  { (void)port; (void)v; }
void __port_out16(int64_t port, int16_t v){ (void)port; (void)v; }
void __port_out32(int64_t port, int32_t v){ (void)port; (void)v; }

/* ---- MSRs ---------------------------------------------------------- */

int64_t __rdmsr(int64_t addr) { (void)addr; return 0; }
void    __wrmsr(int64_t addr, int64_t val) { (void)addr; (void)val; }

/* ---- IRQ/SMI checks ----------------------------------------------- */

int64_t __check_pending_irq(void) { return -1; }
bool    __check_pending_smi(void) { return false; }

/* ---- misc system --------------------------------------------------- */

void    __wait(void) {}
/* __rdtsc / __rdrand64 / __rdseed64 clash with clang builtins, so the
 * weak `ud2` stubs from gen_stubs.sh provide them. */
int32_t __stmxcsr(void) { return 0x1F80; }
void    __ldmxcsr(int32_t v) { (void)v; }
void    __syscall(int64_t a, int64_t b) { (void)a; (void)b; }
void    __software_interrupt(int8_t v) { (void)v; }

void __fxsave(int64_t a)    { (void)a; }
void __fxsave64(int64_t a)  { (void)a; }
void __fxrstor(int64_t a)   { (void)a; }
void __fxrstor64(int64_t a) { (void)a; }
