// Ackermann function — exercises deep mutual recursion through a
// shared specialization. Stresses the spec cache and the
// monomorphisation worklist (every recursive call eventually
// terminates at the same int->int spec).

default Order dec

$include <prelude.sail>
function ackermann(m : int, n : int) -> int =
  if m == 0 then n + 1
  else if n == 0 then ackermann(m - 1, 1)
  else ackermann(m - 1, ackermann(m, n - 1))

val main : unit -> unit

function main() = {
  print_int(ackermann(0, 0));
  print_int(ackermann(1, 1));
  print_int(ackermann(2, 2));
  print_int(ackermann(3, 3))
}

// EXPECT:
// 1
// 3
// 7
// 61
