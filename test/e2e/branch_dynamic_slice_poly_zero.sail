// Regression: a branch-shaped dynamic slice used as the argument to a
// polymorphic bits('n) helper could be dropped to the unsliced base on
// the dynamic path.
//
// Minimal shape from x86 PCMPISTRI/PCMPISTRM:
//   let lo = if ub == 7 then i * 16 else i * 8;
//   let hi = if ub == 7 then lo + 15 else lo + 7;
//   zeroq(x[hi .. lo])
//
// Pre-fix, the dynamic version lowered as zeroq$B128(x), so every call
// tested the whole 128-bit input instead of the selected byte/word lane.

default Order dec

$include <prelude.sail>
register UB : int
register I : int

val zeroq : forall 'n. bits('n) -> bit
function zeroq(x) = x == zeros()

function lane_is_zero(x : bits(128), ub : int, i : int) -> bit = {
  let lo = if ub == 7 then i * 16 else i * 8;
  let hi = if ub == 7 then lo + 15 else lo + 7;
  zeroq(x[hi .. lo])
}

val main : unit -> unit

function main() = {
  let x : bits(128) = 0x112233445566778899AABBCCDDEEFF00;

  UB = 15; I = 0; print_bits(lane_is_zero(x, UB, I));
  UB = 15; I = 1; print_bits(lane_is_zero(x, UB, I));
  UB = 7; I = 0; print_bits(lane_is_zero(x, UB, I));
  UB = 7; I = 1; print_bits(lane_is_zero(x, UB, I))
}

// EXPECT:
// 0x1
// 0x0
// 0x0
// 0x0
