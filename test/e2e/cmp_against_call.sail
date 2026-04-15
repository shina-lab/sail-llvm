// Repro for an exec_div bug: an `if quotient >= pow2(os)` shape
// where the comparison's right operand is a call to a runtime
// extern lowered the comparison's right side as a literal 0 and
// dropped the call result, so the bound check always fired.

default Order dec

$include <prelude.sail>
val pow2 : int -> int

function check(quotient : int, os : int) -> int =
  if quotient >= pow2(os) then 1 else 0

val main : unit -> unit

function main() = {
  print_int(check(14, 16));      // 14 < 65536 -> 0
  print_int(check(70000, 16));   // 70000 >= 65536 -> 1
  print_int(check(7, 4));        // 7 >= 16 -> 0
  print_int(check(20, 4))        // 20 >= 16 -> 1
}

// EXPECT:
// 0
// 1
// 0
// 1
