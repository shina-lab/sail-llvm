// C implementation of test extern: val test_read80 : int -> bits(80)
//
// sailc uses an out-pointer for externs with polymorphic bitvector
// returns (classified as Lbits in OCaml Sail's type system).
// All user externs also receive a state pointer.
// Calling convention: void test_read80(void *out, void *state, int64_t arg)

#include <stdint.h>
#include <string.h>

void test_read80(void *out, void *state, int64_t arg) {
    (void)state;
    // Write a known 80-bit value:
    // Low 64 bits = arg
    // High 16 bits = 0xABCD
    uint8_t buf[16];
    memset(buf, 0, sizeof(buf));
    memcpy(buf, &arg, 8);       // bytes 0-7: low 64 bits
    uint16_t hi = 0xABCD;
    memcpy(buf + 8, &hi, 2);    // bytes 8-9: high 16 bits
    memcpy(out, buf, 16);       // copy full 128-bit padded buffer
}
