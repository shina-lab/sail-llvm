// C implementation of: val zcount_ones : forall 'n. (bits('n), int('n)) -> int
//
// Counts the number of set bits in the bitvector.
// The bitvector is passed as lbits (variable-width).

#include <stdint.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

__int128 zcount_ones(void *state, struct lbits val, __int128 nbits) {
    (void)state;
    (void)nbits;
    __int128 count = 0;
    uint64_t remaining = val.len;
    for (int i = 0; remaining > 0 && i < 16; i++) {
        uint64_t word = val.bits[i];
        // Only count bits within the actual width
        if (remaining < 64) {
            word &= (1ULL << remaining) - 1;
        }
        count += __builtin_popcountll(word);
        remaining = remaining > 64 ? remaining - 64 : 0;
    }
    return count;
}
