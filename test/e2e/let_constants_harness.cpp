#include "Model_let_constants.h"

using namespace sail_test::let_constants;

int main() {
  Model_let_constants m;
  m.model_init();
  bool ok = m.zEVENT == m.zBASE + 1 && m.zENABLED &&
            m.zMASK == 0x8000000000000001ULL &&
            CONVERT_OF(mach_int, sail_int)(m.zDISPLACEMENT) == -7 &&
            CONVERT_OF(mach_int, sail_int)(m.zNEXT) == -6;
  m.zmain(UNIT);
  m.model_fini();
  return ok ? 0 : 1;
}
