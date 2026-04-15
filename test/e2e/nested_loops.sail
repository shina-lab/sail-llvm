// Two sequential foreach loops and one nested foreach. Verifies
// that the foreach induction-variable allocas don't accidentally
// alias and that nested loops correctly restart their inner
// counter on each outer iteration.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  var sum1 : int = 0;
  foreach (i from 1 to 10) sum1 = sum1 + i;
  print_int(sum1);

  var sum2 : int = 0;
  foreach (i from 1 to 100 by 2) sum2 = sum2 + i;
  print_int(sum2);

  var prod : int = 1;
  foreach (i from 1 to 5) {
    foreach (j from 1 to 3) {
      prod = prod + i * j
    }
  };
  print_int(prod)
}

// EXPECT:
// 55
// 2500
// 91
