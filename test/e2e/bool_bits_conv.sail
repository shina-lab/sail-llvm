// `bool_to_bits(b)` / `bits_to_bool(bv)` — sema known builtins,
// presumably the riscv-sail convention spellings. `bool_to_bits`
// makes a bits(1), `bits_to_bool` tests "non-zero".

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_bits(bool_to_bits(true));    // 0b1
  print_bits(bool_to_bits(false));   // 0b0
  print_int(if bits_to_bool(0b1 : bits(1)) then 1 else 0); // 1
  print_int(if bits_to_bool(0b0 : bits(1)) then 1 else 0)  // 0
}

// EXPECT:
// 0b1
// 0b0
// 1
// 0
