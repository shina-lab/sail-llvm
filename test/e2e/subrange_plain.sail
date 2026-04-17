// `subrange(v, hi, lo)` — sema lists a plain `subrange` next to the
// `_bits` suffixed variants. Should behave like vector_subrange.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(16) = 0xABCD;
  print_bits(subrange(x, 7, 0));    // 0xCD
  print_bits(subrange(x, 11, 4));   // 0xBC
  print_bits(subrange(x, 15, 12))   // 0xA
}

// EXPECT:
// 0xCD
// 0xBC
// 0xA
