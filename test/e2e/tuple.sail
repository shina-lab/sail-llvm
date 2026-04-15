default Order dec

$include <prelude.sail>
function divmod(a : int, b : int) -> (int, int) =
  (a / b, a % b)

val main : unit -> unit

function main() = {
  let (q, r) = divmod(17, 5);
  print_int(q);
  print_int(r);
  let (q2, r2) = divmod(100, 7);
  print_int(q2);
  print_int(r2)
}

// EXPECT:
// 3
// 2
// 14
// 2
