default Order dec
$include <prelude.sail>

union Color = { Red : unit, Green : unit, Blue : unit }

val main : unit -> unit
function main() = {
  let a : Color = Red();
  let b : Color = Red();
  let c : Color = Blue();
  if a == b then print_endline("red=red") else print_endline("red!=red");
  if a == c then print_endline("red=blue") else print_endline("red!=blue");
  if Green() == Green() then print_endline("g=g") else print_endline("g!=g")
}

// EXPECT:
// red=red
// red!=blue
// g=g
