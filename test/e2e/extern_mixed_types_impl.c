// C implementations for mixed-type extern tests.
// Matches the OCaml Sail C++ binding calling convention:
// - All externs receive state as first parameter
// - Polymorphic bits('n) returns use lbits with sret
// - Polymorphic bits('n) params use lbits with byval
// - Fixed-width bits(N<=64) use uintN_t
// - int uses int64_t
// - unit returns int64_t (UNIT=0)

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

static uint8_t memory[65536];

// zmock_mem_read: (bits(64), int('n)) -> bits('n)
// sret return (lbits), state, addr (uint64_t), nbits (int64_t)
struct lbits zmock_mem_read(void *state, uint64_t addr, __int128 nbits) {
    (void)state;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = (uint64_t)nbits;
    int bytes = (int)(nbits / 8);
    memcpy(result.bits, &memory[addr & 0xFFFF], bytes < 128 ? bytes : 128);
    return result;
}

// zmock_mem_write: (bits(64), int('n), bits('n)) -> unit
// state, addr (uint64_t), nbits (int64_t), data (lbits byval)
__int128 zmock_mem_write(void *state, uint64_t addr, __int128 nbits,
                       struct lbits data) {
    (void)state;
    int bytes = (int)(nbits / 8);
    memcpy(&memory[addr & 0xFFFF], data.bits, bytes < 128 ? bytes : 128);
    return 0; // UNIT
}

// znarrow_op: bits(16) -> bits(8)
// state, val (uint16_t) -> uint8_t
uint8_t znarrow_op(void *state, uint16_t val) {
    (void)state;
    return (uint8_t)(val & 0xFF);
}
