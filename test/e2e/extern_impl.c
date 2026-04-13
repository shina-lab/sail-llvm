#include <stdint.h>
/* Implementations of zmem_read / zmem_write for the e2e_extern test.
 * All user externs receive a state pointer as their first argument,
 * matching OCaml Sail's calling convention. */
static uint64_t mem[256];
void zmem_write(void *state, __int128 addr, __int128 val) { (void)state; mem[(int)addr] = (uint64_t)val; }
__int128 zmem_read(void *state, __int128 addr) { (void)state; return (__int128)mem[(int)addr]; }
