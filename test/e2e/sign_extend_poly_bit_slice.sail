// Regression: sign_extend on a single-bit slice extracted from a
// polymorphic-width bitvector at a dynamic index. Mirrors the shape
// sail-x86's 2-operand IMUL uses when computing CF/OF:
//
//   w : bits('os * 2)
//   CF = is_nonzero(w['os * 2 - 1 .. 'os] ^ sign_extend(w['os - 1]))
//
// The bit slice `w['os - 1]` returns a scalar `bit`. sign_extend
// applied to it must broadcast the bit across the target width.
// sail-llvm's fix for the bitone/bitzero literals did not cover this
// polymorphic-index case — under sailc the broadcast silently
// degrades to a 1-bit value, flipping IMUL's overflow flag and
// triggering a Linux-boot drift that shows up tens of millions of
// cycles later.

default Order dec

$include <prelude.sail>

val top_ext : forall 'n, 'n in {16, 32, 64, 128}. (implicit('n), bits('n)) -> bits('n)
function top_ext(n, b) = sign_extend(b['n - 1])

val main : unit -> unit

function main() = {
  // 64-bit variant mirrors the IMUL case.
  print_bits(top_ext(64, 0x0000000000000000));
  print_bits(top_ext(64, 0x7FFFFFFFFFFFFFFF));
  print_bits(top_ext(64, 0x8000000000000000));
  print_bits(top_ext(64, 0xFFFFFFFFFFFFFFFF));
  // 128-bit variant mirrors `w` (2*os = 128 for 64-bit IMUL).
  print_bits(top_ext(128, 0x00000000000000000000000000000000));
  print_bits(top_ext(128, 0x80000000000000000000000000000000))
}

// EXPECT:
// 0x0000000000000000
// 0x0000000000000000
// 0xFFFFFFFFFFFFFFFF
// 0xFFFFFFFFFFFFFFFF
// 0x00000000000000000000000000000000
// 0xFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFFF
