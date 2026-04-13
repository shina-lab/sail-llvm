// C implementations for extern_called_from_sail test.
// All externs receive state as first parameter.
// Polymorphic bits('n) returns use lbits with sret.
// Polymorphic bits('n) params use lbits with byval.

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

static uint8_t memory[65536];

// zmem_store: (bits(64), int('n), bits('n)) -> unit
// state, addr (uint64_t), nbits (int64_t), data (lbits byval)
__int128 zmem_store(void *state, uint64_t addr, __int128 nbits,
                  struct lbits data) {
    (void)state;
    int bytes = (int)(nbits / 8);
    memcpy(&memory[addr & 0xFFFF], data.bits, bytes < 128 ? bytes : 128);
    return 0; // UNIT
}

// zmem_load: (bits(64), int('n)) -> bits('n)
// sret return (lbits), state, addr (uint64_t), nbits (int64_t)
struct lbits zmem_load(void *state, uint64_t addr, __int128 nbits) {
    (void)state;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = (uint64_t)nbits;
    int bytes = (int)(nbits / 8);
    memcpy(result.bits, &memory[addr & 0xFFFF], bytes < 128 ? bytes : 128);
    return result;
}
