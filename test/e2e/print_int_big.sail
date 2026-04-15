default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : int = 1000000000000;
  let b : int = a * a;
  print_int(b)
}

// EXPECT:
// 1000000000000000000000000
