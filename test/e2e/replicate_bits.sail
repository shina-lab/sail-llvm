// `replicate_bits(v, n)` — stack n copies of v into a wider
// bitvector. Sema lists this as a known builtin and the x86 prelude
// leans on it for things like sign-propagating mask operands.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print_bits(replicate_bits(0xab : bits(8), 2));   // 0xABAB
  print_bits(replicate_bits(0b1 : bits(1), 4));    // 0xF
  print_bits(replicate_bits(0xf : bits(4), 3))     // 0xFFF
}

// EXPECT:
// 0xABAB
// 0xF
// 0xFFF
