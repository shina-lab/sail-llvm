// zero_extend / sign_extend with the explicit-width form
// `zero_extend(width, value)`. The Sail prelude declares
//   zero_extend : (implicit('m), bits('n)) -> bits('m)
// so when the user explicitly fills the implicit slot, the
// width comes FIRST and the bitvector value comes LAST. An
// earlier version of our SIR builder treated children[0] as
// the value, which silently dropped the bitvector and zero-
// extended the width literal instead — every sail-x86 MOVZX
// landed in the destination register holding `os` (= 16),
// not the actual operand byte.

default Order dec

$include <prelude.sail>
function ze16(x : bits(8)) -> bits(16) = zero_extend(16, x)
function se16(x : bits(8)) -> bits(16) = sign_extend(16, x)
function ze32(x : bits(8)) -> bits(32) = zero_extend(32, x)

val main : unit -> unit

function main() = {
  print_bits(ze16(0x80));   // 0x0080
  print_bits(se16(0x80));   // 0xFF80
  print_bits(ze16(0x7f));   // 0x007F
  print_bits(se16(0x7f));   // 0x007F
  print_bits(ze32(0xff))    // 0x000000FF
}

// EXPECT:
// 0x0080
// 0xFF80
// 0x007F
// 0x007F
// 0x000000FF
