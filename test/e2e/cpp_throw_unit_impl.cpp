#include "cpp_throw_unit.h"

int main() {
  model::Model m;
  m.model_init();
  if (!m.zcheck(UNIT) || m.have_exception)
    return 1;
  m.zfail = true;
  (void)m.zcheck(UNIT);
  bool ok = m.have_exception && m.current_exception->kind == model::Kind_zFault;
  m.model_fini();
  return !ok;
}
