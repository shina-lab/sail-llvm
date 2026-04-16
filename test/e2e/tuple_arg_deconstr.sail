default Order dec
$include <prelude.sail>

// Function that takes a tuple as a single arg (explicit tuple type)
val sum_pair : (int, int) -> int
function sum_pair(p) = match p { (a, b) => a + b }

val swap_pair : (int, int) -> (int, int)
function swap_pair(p) = match p { (a, b) => (b, a) }

val main : unit -> unit
function main() = {
  // Pass a let-bound tuple
  let p : (int, int) = (10, 20);
  print_int(sum_pair(p));    // 30

  // Destructure after swap
  let q : (int, int) = swap_pair(p);
  let (a, b) : (int, int) = q;
  print_int(a);              // 20
  print_int(b);              // 10

  // Pass tuple constructed inline
  print_int(sum_pair((3, 4)));   // 7
  print_int(sum_pair((-1, 1)));  // 0

  // Chained
  let (x, y) : (int, int) = swap_pair(swap_pair((100, 200)));
  print_int(x);              // 100
  print_int(y)               // 200
}

// EXPECT:
// 30
// 20
// 10
// 7
// 0
// 100
// 200
