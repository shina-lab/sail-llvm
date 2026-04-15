// Chained if/else returning a string. Previously the inner ifs
// inherited the function-level return type from the expected_ty
// stack, so a numeric inner if (`if n < 0 then 0 - n else n`) got
// allocated a string slot and stored ints into it, garbling
// everything downstream.

default Order dec

$include <prelude.sail>
function classify(s : int) -> string = {
  let absval = if s < 0 then 0 - s else s;
  if absval < 10 then "small"
  else if absval < 100 then "medium"
  else if absval < 1000 then "large"
  else "huge"
}

val main : unit -> unit

function main() = {
  print_endline(classify(5));
  print_endline(classify(50));
  print_endline(classify(500));
  print_endline(classify(5000));
  print_endline(classify(0 - 7))
}

// EXPECT:
// small
// medium
// large
// huge
// small
