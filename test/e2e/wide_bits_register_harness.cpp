#include "Model_wide_bits_register.h"

// Applications define their own lbits helpers in the model namespace.
// A qualified call on a register must still select the field overload.
namespace sail_test::wide_bits_register {
void bytes_to_bits(lbits *, const uint8_t *, size_t, size_t) = delete;
void bits_to_bytes(lbits, uint8_t *, size_t) = delete;
} // namespace sail_test::wide_bits_register

int main() {
  namespace model = sail_test::wide_bits_register;
  model::Model_wide_bits_register m;
  m.zsail_register_init();
  const uint8_t in[10] = {1, 2, 3, 4, 5, 6, 7, 8, 9, 10};
  uint8_t out[10] = {};
  model::bytes_to_bits(&m.zr80, in, sizeof(in), 80);
  model::bits_to_bytes(m.zr80, out, sizeof(out));
  if (std::memcmp(in, out, sizeof(in)) != 0)
    return 1;
  m.zmain();
}
