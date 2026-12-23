#include "cpp_vector_length.h"

int main() {
  model::Model m;
  m.model_init();
  m.zvalues.data[0] = 42;
  bool ok = m.zvalues.len == 3 && m.zread_first(UNIT) == 42;
  m.model_fini();
  return !ok;
}
