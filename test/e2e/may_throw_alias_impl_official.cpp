#include <cstdio>
#include "may_throw_alias.h"

int main() {
  model::Model m;
  m.model_init();
  auto ok = m.ztranslate(0);
  if (ok != 0x1234ull) {
    std::printf("FAIL: ztranslate(0)=0x%llx\n", (unsigned long long) ok);
    return 1;
  }
  if (m.have_exception) {
    std::printf("FAIL: unexpected exception on success path\n");
    return 1;
  }
  m.have_exception = false;
  (void) m.ztranslate(1);
  if (!m.have_exception) {
    std::printf("FAIL: missing exception after throw\n");
    return 1;
  }
  m.have_exception = false;
  std::printf("ok=0x%llx\n", (unsigned long long) ok);
  std::printf("throw_seen=%d\n", (int) m.have_exception);
  m.model_fini();
  return 0;
}
