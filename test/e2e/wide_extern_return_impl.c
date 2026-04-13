// C implementation of test extern: val ztest_read80 : int -> bits(80)
//
// sailc uses sret for externs with polymorphic bitvector returns
// (LBits type). The lbits struct is { uint64_t len; uint64_t bits[16]; }.
// All user externs also receive a state pointer.
// Calling convention: void ztest_read80(lbits *sret, void *state, int64_t arg)

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

struct lbits ztest_read80(void *state, __int128 arg) {
    (void)state;
    // Return a known 80-bit value:
    // Low 64 bits = arg
    // High 16 bits = 0xABCD
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = 80;
    result.bits[0] = (uint64_t)arg;    // low 64 bits
    result.bits[1] = 0xABCD;           // high 16 bits
    return result;
}
