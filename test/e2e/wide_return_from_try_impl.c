#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

static uint8_t memory[65536];

int64_t zmem_store(void *state, uint64_t addr, int64_t nbits,
                  struct lbits data) {
    (void)state;
    int bytes = (int)(nbits / 8);
    memcpy(&memory[addr & 0xFFFF], data.bits, bytes < 128 ? bytes : 128);
    return 0;
}

struct lbits zmem_load(void *state, uint64_t addr, int64_t nbits) {
    (void)state;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = (uint64_t)nbits;
    int bytes = (int)(nbits / 8);
    memcpy(result.bits, &memory[addr & 0xFFFF], bytes < 128 ? bytes : 128);
    return result;
}
