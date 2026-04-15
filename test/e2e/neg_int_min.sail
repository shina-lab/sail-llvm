default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let a : int = -9223372036854775808;
  print_int(-a);
  print_int(a * 2);
  print_int(-a - 1)
}

// EXPECT:
// 9223372036854775808
// -18446744073709551616
// 9223372036854775807
