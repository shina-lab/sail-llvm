// `vector_subrange(v, hi, lo)` / `subrange_bits(v, hi, lo)` — named
// forms of bitvector slice `v[hi..lo]`.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  let x : bits(16) = 0xABCD;
  print_bits(vector_subrange(x, 7, 0));    // 0xCD
  print_bits(vector_subrange(x, 15, 8));   // 0xAB
  print_bits(subrange_bits(x, 11, 4))      // 0xBC
}

// EXPECT:
// 0xCD
// 0xAB
// 0xBC
