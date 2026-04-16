default Order dec
$include <prelude.sail>

union exception = {
  Many : (int, int, int, int, int)
}

val main : unit -> unit
function main() = {
  try {
    throw(Many((1, 2, 3, 4, 5)))
  } catch {
    Many((a, b, c, d, e)) => {
      print_int(a);
      print_int(b);
      print_int(c);
      print_int(d);
      print_int(e)
    }
  }
}

// EXPECT:
// 1
// 2
// 3
// 4
// 5
