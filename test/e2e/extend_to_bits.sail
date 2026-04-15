// to_bits / zero_extend / sign_extend with explicit target widths.
// to_bits was not a builtin (linker error). zero_extend / sign_extend
// take the explicit width as the FIRST argument (Sail prelude is
// `(implicit('m), bits('n)) -> bits('m)`); the bitvector value is
// the LAST argument.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let v = to_bits(8, 42);
  print_bits(v);
  let w = to_bits(16, 0xabcd);
  print_bits(w);
  let z = zero_extend(16, 0x1f : bits(8));
  print_bits(z);
  let s = sign_extend(16, 0xff : bits(8));
  print_bits(s);
  let z2 = zero_extend(16, 0x80 : bits(8));
  print_bits(z2);
  let s2 = sign_extend(16, 0x80 : bits(8));
  print_bits(s2)
}

// EXPECT:
// 0x2A
// 0xABCD
// 0x001F
// 0xFFFF
// 0x0080
// 0xFF80
