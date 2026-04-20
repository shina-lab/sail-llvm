// `val name : A <-> B` auto-declares both directions: the forward
// `name : A -> B` and a companion `name_backwards : B -> A`.
// The sema mapping redirect needs `name_backwards` to have a Fn
// type in globals to rewrite call sites against; when the user
// provides `function name(a) = ...` and `function name_backwards(b)
// = ...` bodies separately, the backwards ValSpec synthesised at
// parse time is what lets sema see the right signature on the
// backward companion before its own FunDef has been processed.
//
// Covers the sail-riscv `val vtype_assembly : string <-> (bits(1),
// bits(1), bits(3), bits(3))` idiom.

default Order dec

$include <prelude.sail>

val op : bits(2) <-> string

function op(b : bits(2)) -> string = match b {
  0b00 => "ADD",
  0b01 => "SUB",
  0b10 => "MUL",
  0b11 => "DIV",
}

function op_backwards(s : string) -> bits(2) = match s {
  "ADD" => 0b00,
  "SUB" => 0b01,
  "MUL" => 0b10,
  "DIV" => 0b11,
  _     => 0b00,
}

function encode(b : bits(2)) -> unit = {
  print_endline(op(b))
}

// Backward call via the forward name. Relies on sema picking up
// the auto-declared `op_backwards` ValSpec and redirecting.
function decode(s : string) -> unit = {
  let b : bits(2) = op(s);
  print_endline(hex_str(unsigned(b)))
}

val main : unit -> unit

function main() = {
  encode(0b10);
  decode("DIV")
}

// EXPECT:
// MUL
// 0x3
