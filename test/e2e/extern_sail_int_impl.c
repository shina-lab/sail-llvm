// C implementations matching the Sail calling convention.
// int parameters are __int128. unit return is __int128 (UNIT=0).
// All externs receive state as first parameter.

#include <stdint.h>

static uint64_t storage[256];

__int128 zadd_ints(void *state, __int128 a, __int128 b) {
    (void)state;
    return a + b;
}

__int128 zstore_value(void *state, __int128 idx, __int128 val) {
    (void)state;
    storage[(int)idx] = (uint64_t)val;
    return 0; // UNIT
}

__int128 zload_value(void *state, __int128 idx) {
    (void)state;
    return (__int128)storage[(int)idx];
}
