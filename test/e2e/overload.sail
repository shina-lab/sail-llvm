// `overload` declarations: parser previously skipped the body and
// produced an empty Decl, so any call to an overload set was an
// undefined external symbol. Now overload sets are stored, and the
// SIR builder picks the first alternative whose first param SIR type
// matches the call's first arg.

default Order dec

$include <prelude.sail>
function add_int(a : int, b : int) -> int = a + b
function add_bits(a : bits(8), b : bits(8)) -> bits(8) = a + b
overload add = {add_int, add_bits}

val main : unit -> unit

function main() = {
  print_int(add(3, 4));
  print_bits(add(0x10 : bits(8), 0x20 : bits(8)))
}

// EXPECT:
// 7
// 0x30
