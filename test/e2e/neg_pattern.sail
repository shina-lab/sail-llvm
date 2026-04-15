// Negative integer literal in pattern position. The parser only
// recognised IntLit at pattern atoms, so `match n { -1 => ... }`
// failed to parse.

default Order dec

$include <prelude.sail>
function classify(n : int) -> string =
  match n {
    -1   => "minus one",
    -100 => "minus hundred",
    0    => "zero",
    1    => "one",
    _    => "other"
  }

val main : unit -> unit

function main() = {
  print_endline(classify(-1));
  print_endline(classify(-100));
  print_endline(classify(0));
  print_endline(classify(1));
  print_endline(classify(42))
}

// EXPECT:
// minus one
// minus hundred
// zero
// one
// other
