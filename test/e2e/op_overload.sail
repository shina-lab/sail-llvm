// Operator overload (\`overload operator & = {and_vec, plus_int}\`)
// shadows the built-in `&` for the matching operand types.
// Previously the parser stored the overload set under the TokKind
// name (\"Amp\"), so call sites that named the operator \"&\" never
// found the overload and dispatch fell through to the built-in.

default Order dec

$include <prelude.sail>
function and_vec(a : bits(8), b : bits(8)) -> bits(8) = a & b
function plus_int(a : int, b : int) -> int = a + b
overload operator & = {and_vec, plus_int}

val main : unit -> unit

function main() = {
  let x : bits(8) = 0xff;
  let y : bits(8) = 0xa5;
  print_bits(x & y);   // and_vec -> 0xa5
  print_int(3 & 4)     // plus_int -> 7
}

// EXPECT:
// 0xA5
// 7
