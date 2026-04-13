#include <stdint.h>

typedef struct {
  int64_t kind;
  union __attribute__((aligned(16))) {
    uint8_t __payload[16];
    uint64_t zSomezIbzK;
  } variants;
} zoption;

zoption zlookup(void *state, uint64_t arg0) {
  (void)state;
  zoption ret = {0};
  ret.kind = 1; // Some
  ret.variants.zSomezIbzK = (arg0 == 0x10) ? 0x1234ull : 0x5678ull;
  return ret;
}
