// C extern that slices a sub-range from a wide bitvector.
// This exercises the same bit extraction that hand-written model externs
// (like x86-externals.cpp) perform via the runtime slice() API.

#include <stdint.h>
#include <string.h>

struct lbits {
    uint64_t len;
    uint64_t bits[16];
};

static uint64_t bitmask(uint64_t n) {
    return n >= 64 ? ~(uint64_t)0 : ((uint64_t)1 << n) - 1;
}

// zextern_slice(data, data_width, start, result_width) -> bits('m)
// Returns data[start+result_width-1 .. start]
struct lbits zextern_slice(void *state, struct lbits data, __int128 data_width,
                          __int128 start, __int128 result_width) {
    (void)state;
    (void)data_width;
    struct lbits result;
    memset(&result, 0, sizeof(result));
    result.len = (uint64_t)result_width;

    uint64_t s = (uint64_t)start;
    uint64_t l = (uint64_t)result_width;
    uint64_t out_words = (l + 63) / 64;

    for (uint64_t i = 0; i < out_words; i++) {
        uint64_t bit_pos = s + i * 64;
        uint64_t word_idx = bit_pos / 64;
        uint64_t bit_off = bit_pos % 64;
        if (word_idx >= 16) break;
        uint64_t v = data.bits[word_idx] >> bit_off;
        if (bit_off != 0 && word_idx + 1 < 16)
            v |= data.bits[word_idx + 1] << (64 - bit_off);
        result.bits[i] = v;
    }
    // Mask off excess bits in top word
    uint64_t top_bits = l % 64;
    if (top_bits != 0 && out_words > 0)
        result.bits[out_words - 1] &= bitmask(top_bits);
    return result;
}
