default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : list(int) = [|1, 2, 3|];
  let b : list(int) = [|1, 2, 3|];
  let c : list(int) = [|1, 2, 4|];
  if a == b then print_endline("a=b") else print_endline("a!=b");
  if a == c then print_endline("a=c") else print_endline("a!=c")
}

// EXPECT:
// a=b
// a!=c
