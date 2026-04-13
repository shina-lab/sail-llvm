#include <cstdio>
#include "may_throw_alias.h"

int main() {
  model::Model m;
  model::zexception ex = {};
  m.current_exception = &ex;

  auto ok = m.ztranslate(0);
  if (ok != 0x1234ull) {
    std::printf("FAIL: ztranslate(0)=0x%llx\n",
                (unsigned long long)ok);
    return 1;
  }
  if (m.have_exception) {
    std::printf("FAIL: unexpected exception on success path\n");
    return 1;
  }

  m.have_exception = false;
  (void)m.ztranslate(1);
  if (!m.have_exception) {
    std::printf("FAIL: missing exception after throw\n");
    return 1;
  }

  std::printf("ok=0x%llx\n", (unsigned long long)ok);
  std::printf("throw_seen=%d\n", (int)m.have_exception);
  return 0;
}
