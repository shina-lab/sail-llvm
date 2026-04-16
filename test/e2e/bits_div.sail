default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : bits(8) = 0x80;
  let b : bits(8) = 0x10;
  // unsigned: 128 / 16 = 8
  // signed: -128 / 16 = -8 (0xF8)
  let c : bits(8) = a / b;
  print_bits(c)
}

// EXPECT:
// 0x08
