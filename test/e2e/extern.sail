default Order dec

$include <prelude.sail>
// Externally-provided functions implemented in C.
val mem_write : (int, int) -> unit
val mem_read : int -> int
val print_int : int -> unit

val main : unit -> unit

function main() = {
  mem_write(0, 42);
  mem_write(1, 100);
  mem_write(2, 7);
  print_int(mem_read(0));
  print_int(mem_read(1));
  print_int(mem_read(2));
  let sum = mem_read(0) + mem_read(1) + mem_read(2);
  print_int(sum)
}

// EXPECT:
// 42
// 100
// 7
// 149
