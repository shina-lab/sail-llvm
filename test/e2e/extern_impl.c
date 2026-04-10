/* Implementations of zmem_read / zmem_write for the e2e_extern test.
 * All user externs receive a state pointer as their first argument,
 * matching OCaml Sail's calling convention. */
static long mem[256];
void zmem_write(void *state, long addr, long val) { (void)state; mem[addr] = val; }
long zmem_read(void *state, long addr) { (void)state; return mem[addr]; }
