#include "Model_wide_bits_out_params.h"

using Model = sail_test::wide_bits_out_params::Model_wide_bits_out_params;

void Model::zwiden(lbits *out, uint64_t x) {
  out->len = 80;
  out->bits[0] = x;
  out->bits[1] = 0x1234;
}

int main() {
  Model m;
  m.zsail_register_init();
  m.zwiden(&m.zacc, 42);
  m.zmain();
  lbits widened = m.zacc;
  if (widened.len != 80 || widened.bits[0] != 42)
    return 3;

  lbits in = {}, out = {};
  in.len = 512;
  for (int i = 0; i < 8; ++i)
    in.bits[i] = i + 1;
  m.zreplace_low(&out, false, in, 99);
  if (out.len != 512 || out.bits[0] != 99)
    return 1;
  for (int i = 1; i < 8; ++i)
    if (out.bits[i] != in.bits[i])
      return 2;
  m.zreplace_low(&m.zwide, false, in, 99);
  lbits field = m.zwide;
  if (field.len != 512 || field.bits[0] != 99 || field.bits[7] != 8)
    return 4;
}
