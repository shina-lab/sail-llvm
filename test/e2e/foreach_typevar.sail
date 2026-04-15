// Verify that foreach loops over a typevar-derived range work,
// using my Phase 4e width polymorphism. Each spec gets a different
// loop bound based on 'n.

default Order dec

$include <prelude.sail>
function count_to(x : bits('n)) -> int = {
  var s : int = 0;
  foreach (i from 1 to 'n) {
    s = s + i
  };
  s
}

val main : unit -> unit

function main() = {
  print_int(count_to(0xff));        // 'n = 8,  sum 1..8 = 36
  print_int(count_to(0xffff));      // 'n = 16, sum 1..16 = 136
  print_int(count_to(0xff_ff_ff))   // 'n = 24, sum 1..24 = 300
}

// EXPECT:
// 36
// 136
// 300
