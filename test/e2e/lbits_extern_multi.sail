// Tests polymorphic extern called with multiple different widths
// in the same program. The extern uses lbits (variable-width)
// so all widths go through the same function symbol.

default Order dec

$include <prelude.sail>
// Polymorphic extern: returns bits('n) for any 'n
val poly_read : forall 'n, 'n > 0. (int, int('n)) -> bits('n)

// Test calling the same extern with different widths
val main : unit -> unit

function main() = {
  // 32-bit call
  let v32 : bits(32) = poly_read(0xDEADBEEF, 32);
  print_int(unsigned(v32));  // 0xDEADBEEF = 3735928559

  // 64-bit call
  let v64 : bits(64) = poly_read(0x1234567890ABCDEF, 64);
  print_int(unsigned(v64));

  // 128-bit call
  let v128 : bits(128) = poly_read(0xCAFEBABE, 128);
  let lo : bits(64) = v128[63..0];
  let hi : bits(64) = v128[127..64];
  print_int(unsigned(lo));   // low 64 = 0xCAFEBABE
  print_int(unsigned(hi))    // high 64 = 0xFEEDFACE (set by C impl)
}

// EXPECT:
// 3735928559
// 1311768467294899695
// 3405691582
// 4277009102
