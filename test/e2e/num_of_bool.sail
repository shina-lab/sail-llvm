// `num_of_bool` — convert bool to {0, 1}. sema lists it; riscv-sail
// relies on the helper for bit-level encodings.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_int(num_of_bool(true));    // 1
  print_int(num_of_bool(false))    // 0
}

// EXPECT:
// 1
// 0
