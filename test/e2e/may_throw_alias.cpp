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

  if (ex.kind != model::Kind_zFault || ex.variants.zFault.ztup0 != 77 ||
      ex.variants.zFault.ztup1 != 9) {
    std::printf("FAIL: wrong Fault payload\n");
    return 1;
  }

  m.have_exception = false;
  (void)m.ztranslate(2);
  if (!m.have_exception || ex.kind != model::Kind_zFault ||
      ex.variants.zFault.ztup0 != -(__int128(1) << 80) ||
      ex.variants.zFault.ztup1 != 0) {
    std::printf("FAIL: truncated wide Fault payload\n");
    return 1;
  }

  m.have_exception = false;
  (void)m.ztranslate(3);
  if (!m.have_exception || ex.kind != model::Kind_zSingle) {
    std::printf("FAIL: missing Single exception\n");
    return 1;
  }
  lbits single = ex.variants.zSingle;
  if (single.len != 128 || single.bits[0] != 7 || single.bits[1] != (1u << 16)) {
    std::printf("FAIL: truncated Single payload\n");
    return 1;
  }

  std::printf("ok=0x%llx\n", (unsigned long long)ok);
  std::printf("throw_seen=%d\n", (int)m.have_exception);
  return 0;
}
