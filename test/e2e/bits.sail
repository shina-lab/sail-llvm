default Order dec

function main() = {
  print_bits(0xff);
  print_bits(0xdeadbeef);
  print_bits(0b1010);
  print_bits(0xff & 0x0f);
  print_bits(0xa0 | 0x05);
  print_bits(0xff ^ 0xaa);
  print_int(unsigned(0xff));
  print_bits(0xdeadbeef[15..0]);
  print_bits(0xdeadbeef[31..16]);
  print_bits(0xab @ 0xcd);
  print_bits(0xdead @ 0xbeef)
}
