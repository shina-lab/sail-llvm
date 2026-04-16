#include <cstdio>
#include "base_name_alias_collision.h"

int main() {
  model::Model m;
  lbits in;
  CREATE(lbits)(&in);
  CONVERT_OF(lbits, fbits)(&in, UINT64_C(0x1234), UINT64_C(64), true);
  lbits out;
  CREATE(lbits)(&out);
  m.zchoose(&out, in);
  uint64_t v = CREATE_OF(fbits, lbits)(out, true);
  KILL(lbits)(&out);
  KILL(lbits)(&in);
  if (v != UINT64_C(0x1234)) {
    std::printf("bad=0x%llx\n", (unsigned long long)v);
    return 1;
  }
  std::printf("ok\n");
  return 0;
}
