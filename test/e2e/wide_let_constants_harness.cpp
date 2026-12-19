#include "Model_wide_let_constants.h"

using namespace sail_test::wide_let_constants;

int main() {
  Model_wide_let_constants m;
  m.model_init();
  bool ok = m.zVALUE.len == 80 && m.zWIDE.len == 256 &&
            CONVERT_OF(fbits, lbits)(m.zVALUE, true) == 0x8000000000000001ULL &&
            CONVERT_OF(fbits, lbits)(m.zWIDE, true) == 0x1234;
  m.zmain(UNIT);
  m.model_fini();
  return ok ? 0 : 1;
}
