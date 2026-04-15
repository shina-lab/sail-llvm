// Tests that constant integer arguments propagate into callee
// specializations. Without this, functions like exec_stos(os, ...)
// where os is a compile-time constant from a case-split don't
// produce per-width specializations, and width-polymorphic calls
// inside the body default to 64-bit.

default Order dec

$include <prelude.sail>
register R : int = 0

val inner : (int, int) -> unit
function inner(width, x) = {
  // Use width to control behavior
  if width == 8 then R = x + 100
  else if width == 16 then R = x + 200
  else R = x + 999
}

val main : unit -> unit

function main() = {
  inner(8, 1);
  print_int(R);
  inner(16, 2);
  print_int(R);
  inner(32, 3);
  print_int(R)
}

// EXPECT:
// 101
// 202
// 1002
