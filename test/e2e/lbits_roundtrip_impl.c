// C implementation of: val zflip_bits : forall 'n. (bits('n), int('n)) -> bits('n)
//
// Flips all bits in the bitvector and returns the result.
// Both parameter and return use lbits (variable-width).

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

struct lbits zflip_bits(void *state, struct lbits val, int64_t nbits) {
    (void)state;
    (void)nbits;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = val.len;
    uint64_t remaining = val.len;
    for (int i = 0; remaining > 0 && i < 16; i++) {
        result.bits[i] = ~val.bits[i];
        // Mask the topmost word to the actual width
        if (remaining < 64) {
            result.bits[i] &= (1ULL << remaining) - 1;
        }
        remaining = remaining > 64 ? remaining - 64 : 0;
    }
    return result;
}
