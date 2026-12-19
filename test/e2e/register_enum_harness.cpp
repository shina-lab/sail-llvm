#include "Model_register_enum.h"

using namespace sail_test::register_enum;

int main() {
  Model_register_enum m;
  m.zsail_register_init();
  zMode initial = m.zmode;
  if (initial != zHigh)
    return 1;
  m.zmode = zLow;
  m.zmain();
  return m.zmode == zHigh ? 0 : 2;
}
