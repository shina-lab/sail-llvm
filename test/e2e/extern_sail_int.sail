// Tests extern functions that take and return sail_int parameters.
// In the OCaml Sail C++ binding, int is passed as sail_int
// (a 1-element int64_t array, pointer-decayed).

default Order dec

$include <prelude.sail>
// Extern taking sail_int and returning int
val add_ints : (int, int) -> int

// Extern taking int and returning unit
val store_value : (int, int) -> unit
val load_value : int -> int

val main : unit -> unit

function main() = {
  // Test int parameter passing
  let sum = add_ints(100, 200);
  print_int(sum);  // 300

  // Test unit return
  store_value(0, 42);
  store_value(1, -17);
  print_int(load_value(0));  // 42
  print_int(load_value(1))   // -17
}

// EXPECT:
// 300
// 42
// -17
