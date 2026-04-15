// Logical && and || on bools. Previously fell through to the
// user-function call path and tried to call symbols literally
// named \"&&\" / \"||\", which the assembler then mangled into
// \"$26$26\" and refused to link.

default Order dec

$include <prelude.sail>
function check(a : bool, b : bool) -> int = {
  if a && b then 1
  else if a || b then 2
  else 0
}

val main : unit -> unit

function main() = {
  print_int(check(true, true));
  print_int(check(true, false));
  print_int(check(false, true));
  print_int(check(false, false))
}

// EXPECT:
// 1
// 2
// 2
// 0
