/* Implementations of mem_read / mem_write for the e2e_extern test. */
static long mem[256];
void mem_write(long addr, long val) { mem[addr] = val; }
long mem_read(long addr) { return mem[addr]; }
