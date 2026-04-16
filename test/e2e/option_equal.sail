default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : option(int) = Some(42);
  let b : option(int) = Some(42);
  let c : option(int) = Some(99);
  let d : option(int) = None();
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c");
  if a == d then print_endline("a=d") else print_endline("a!=d")
}

// EXPECT:
// a=b
// a!=c
// a!=d
