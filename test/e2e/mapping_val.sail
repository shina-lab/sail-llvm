// `val name : LhsTy <-> RhsTy` form for mapping signatures, the
// canonical pairing of an inline-typed val spec with a separately
// declared mapping body. The parser collapses the bidirectional
// type to a forward LhsTy -> RhsTy function type, so sema and IR
// see it as a regular signature.

default Order dec

$include <prelude.sail>
val opcode_name : bits(2) <-> string
mapping opcode_name = {
  0b00 <-> "ADD",
  0b01 <-> "SUB",
  0b10 <-> "AND",
  0b11 <-> "OR"
}

val flag_char : bool <-> string
mapping flag_char = {
  true  <-> "y",
  false <-> "n"
}

val main : unit -> unit

function main() = {
  print_endline(opcode_name(0b00));
  print_endline(opcode_name(0b01));
  print_endline(opcode_name(0b10));
  print_endline(opcode_name(0b11));
  print_endline(flag_char(true));
  print_endline(flag_char(false))
}

// EXPECT:
// ADD
// SUB
// AND
// OR
// y
// n
