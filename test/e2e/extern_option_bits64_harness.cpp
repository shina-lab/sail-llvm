// Harness for the class_api_extern_option_bits64 test.
// Completes the generated Model::zlookup extern with a concrete body,
// then drives zmain through the generated class. The qualified names
// here must match the CLASS_NAME / NAMESPACE that the cmake runner
// passes to sailc.

#include "Model_extern_option_bits64.h"

using Model = sail_test::extern_option_bits64::Model_extern_option_bits64;

void Model::zlookup(struct zoptionzIbzK *rop, uint64_t arg0) {
  rop->kind = Kind_zSomezIbzK;
  uint64_t v = (arg0 == 0x10) ? 0x1234ull : 0x5678ull;
  CREATE_OF(lbits, fbits)(&rop->variants.zSomezIbzK, v, 64, true);
}

int main() {
  Model m;
  m.zsail_register_init();
  m.zmain();
  return 0;
}
