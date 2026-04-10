// C implementations matching the OCaml Sail calling convention.
// int parameters are int64_t. unit return is int64_t (UNIT=0).
// All externs receive state as first parameter.

#include <stdint.h>

static int64_t storage[256];

int64_t zadd_ints(void *state, int64_t a, int64_t b) {
    (void)state;
    return a + b;
}

int64_t zstore_value(void *state, int64_t idx, int64_t val) {
    (void)state;
    storage[idx] = val;
    return 0; // UNIT
}

int64_t zload_value(void *state, int64_t idx) {
    (void)state;
    return storage[idx];
}
