default Order dec
$include <prelude.sail>

let CONSTANT : int = 42
let BITS_C : bits(8) = 0xAB
let PAIR : (int, int) = (10, 20)

val main : unit -> unit
function main() = {
  print_int(CONSTANT);       // 42
  print_bits(BITS_C);        // 0xAB
  let (a, b) : (int, int) = PAIR;
  print_int(a);              // 10
  print_int(b);              // 20

  // Use in expression:
  print_int(CONSTANT * 2);   // 84
  print_int(CONSTANT + a + b)  // 42+10+20 = 72
}

// EXPECT:
// 42
// 0xAB
// 10
// 20
// 84
// 72
