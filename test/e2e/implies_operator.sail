// Test ==> (implication) operator: a ==> b ≡ !a || b

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() -> unit = {
  let r1 = false ==> false;   // true
  let r2 = true ==> true;     // true
  let r3 = true ==> false;    // false
  print_int(if r1 then 1 else 0);
  print_int(if r2 then 1 else 0);
  print_int(if r3 then 1 else 0)
}

// EXPECT:
// 1
// 1
// 0
