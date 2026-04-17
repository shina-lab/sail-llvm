// `slice(v, start, len)` — Sail prelude bitvector slice. Extracts
// `len` bits starting at `start`. sema lists this as a known builtin.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(16) = 0xABCD;
  // low byte
  print_bits(slice(x, 0, 8));   // 0xCD
  // high byte
  print_bits(slice(x, 8, 8));   // 0xAB
  // middle nibble
  print_bits(slice(x, 4, 8))    // 0xBC
}

// EXPECT:
// 0xCD
// 0xAB
// 0xBC
