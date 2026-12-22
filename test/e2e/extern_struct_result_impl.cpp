#include "extern_struct_result.h"

namespace model {
// The same C++ externs must work with either compiler.
struct zsmall_result Model::zcompute(uint64_t x) {
  zsmall_result result;
  result.zr = x + 1;
  result.zflags = 0x29;
  return result;
}

static void copy_wide(lbits *dst, lbits x) { COPY(lbits)(dst, x); }

void Model::zecho_wide(struct zwide_result *out, lbits x) {
  copy_wide(&out->zdata.zr, x);
  out->zflags = 0x43;
}
} // namespace model

int main() {
  model::Model m;
  m.model_init();
  bool ok = m.zexecute(0x89abcdef - 1);
  m.model_fini();
  return !ok;
}
