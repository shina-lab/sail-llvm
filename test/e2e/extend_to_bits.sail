// to_bits / zero_extend / sign_extend with explicit target widths.
// to_bits was not a builtin (linker error). zero_extend / sign_extend
// were taking the LAST arg as the value, so the explicit-width form
// `zero_extend(bv, n)` evaluated `n` as the value.

default Order dec

function main() = {
  let v = to_bits(8, 42);
  print_bits(v);
  let w = to_bits(16, 0xabcd);
  print_bits(w);
  let z = zero_extend(0x1f : bits(8), 16);
  print_bits(z);
  let s = sign_extend(0xff : bits(8), 16);
  print_bits(s);
  let z2 = zero_extend(0x80 : bits(8), 16);
  print_bits(z2);
  let s2 = sign_extend(0x80 : bits(8), 16);
  print_bits(s2)
}

// EXPECT:
// 0x2A
// 0xABCD
// 0x001F
// 0xFFFF
// 0x0080
// 0xFF80
