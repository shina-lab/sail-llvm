#include "tuple_alias.h"

int main() {
  model::Model m;
  const auto result = m.zwords(1, 2);
  return result.ztup0 != 1 || result.ztup1 != 2 ||
         result.ztup2 != 0x12345678 || result.ztup3 != 0x87654321;
}
