// C implementation of: val zpoly_read : forall 'n. (int, int('n)) -> bits('n)
//
// Returns an lbits whose low 64 bits are the first argument,
// and whose high 64 bits are 0xFEEDFACE (for widths > 64).

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

struct lbits zpoly_read(void *state, __int128 val, __int128 nbits) {
    (void)state;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = (uint64_t)nbits;
    result.bits[0] = (uint64_t)val;
    if (nbits > 64)
        result.bits[1] = 0xFEEDFACE;
    return result;
}
