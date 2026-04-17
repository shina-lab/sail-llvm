// `hex_bits_str(v)` — hex-string format a bitvector. Matches
// `string_of_bits` (already implemented) — both are prelude aliases
// for the same runtime helper.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_endline(hex_bits_str(0xAB : bits(8)));
  print_endline(hex_bits_str(0xDEADBEEF : bits(32)));
  print_endline(hex_bits_str(0x0 : bits(4)))
}

// EXPECT:
// 0xAB
// 0xDEADBEEF
// 0x0
