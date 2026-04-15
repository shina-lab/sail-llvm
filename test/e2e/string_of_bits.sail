// string_of_bits / BitStr / bits_str builtin — formats a bitvector
// as a width-padded hex string. sail-x86 disassembly uses this to
// print operand bytes inline. Previously fell through to an
// undefined external symbol.

default Order dec

$include <prelude.sail>
function fmt(v : bits(16)) -> string =
  "[" ^ string_of_bits(v) ^ "]"

val main : unit -> unit

function main() = {
  print_endline(fmt(0xabcd));
  print_endline(string_of_bits(0x42 : bits(8)));
  print_endline(string_of_bits(0x0 : bits(4)));
  print_endline(string_of_bits(0xdeadbeef : bits(32)))
}

// EXPECT:
// [0xABCD]
// 0x42
// 0x0
// 0xDEADBEEF
