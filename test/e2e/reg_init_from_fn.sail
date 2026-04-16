default Order dec
$include <prelude.sail>

struct Counter = { n : int, step : int }

val make_counter : int -> Counter
function make_counter(initial) = struct { n = initial, step = 1 }

register C : Counter = make_counter(100)
register D : Counter = make_counter(0)

val main : unit -> unit
function main() = {
  print_int(C.n);     // 100
  print_int(C.step);  // 1
  print_int(D.n);     // 0
  print_int(D.step);  // 1

  C = { C with n = C.n + C.step };
  print_int(C.n)      // 101
}

// EXPECT:
// 100
// 1
// 0
// 1
// 101
