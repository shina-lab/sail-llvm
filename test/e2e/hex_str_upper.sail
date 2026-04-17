// `hex_str_upper(n)` — uppercase hex string representation of int.
// sema lists this as a known builtin.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_endline(hex_str_upper(255));
  print_endline(hex_str_upper(0));
  print_endline(hex_str_upper(0xabcdef))
}

// EXPECT:
// 0xFF
// 0x0
// 0xABCDEF
