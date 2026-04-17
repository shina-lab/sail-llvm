// `add_bits_int` / `sub_bits_int` — bits('n) +/- int -> bits('n).
// Modular wrap at width. Sema lists these as known builtins.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_bits(add_bits_int(0xfe : bits(8), 3));  // 0x01 (wraps)
  print_bits(add_bits_int(0x10 : bits(8), 5));  // 0x15
  print_bits(sub_bits_int(0x02 : bits(8), 3));  // 0xFF (wraps)
  print_bits(sub_bits_int(0x20 : bits(8), 3))   // 0x1D
}

// EXPECT:
// 0x01
// 0x15
// 0xFF
// 0x1D
