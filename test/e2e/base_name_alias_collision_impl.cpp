#include <cstdio>
#include "base_name_alias_collision.h"

int main() {
  model::Model m;
  uint64_t v = m.zchoose(0x1234ull);
  if (v != 0x1234ull) {
    std::printf("bad=0x%llx\n", (unsigned long long)v);
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
