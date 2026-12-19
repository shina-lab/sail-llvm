#include "extern_exception.h"

namespace model {
unit Model::zinterrupt(uint64_t code) {
  if (code) {
    current_exception->kind = Kind_zFault;
    current_exception->variants.zFault.ztup0 = code;
    current_exception->variants.zFault.ztup1 = 0xdeadbeef;
    have_exception = true;
  }
  return UNIT;
}
}

int main() {
  model::Model m;
  m.model_init();
  auto caught = m.zexecute(1);
  bool pending = m.have_exception;
  auto normal = m.zexecute(0);
  m.model_fini();
  return caught != 0xdeadbeef || pending || normal != 0;
}
