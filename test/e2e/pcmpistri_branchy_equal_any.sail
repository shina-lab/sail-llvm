// Reduced reproducer for the post-RNG first x86 divergence around
// PCMPISTRI.
//
// The SSE details are irrelevant. The compiler bug survives with:
// - a branch-shaped runtime slice base
// - a branch-shaped runtime slice width (`+15` vs `+7`)
// - one equality on the resulting slices
//
// With UB=15 and I=1, the else arm should compare:
//   a[15 .. 8] == b[47 .. 40]
// which is `0x3a == 0x3a`, so the correct result is 1.
//
// This shape is still accepted by the official Sail typechecker, unlike
// the even more aggressively minimized single-expression variant.
//
// Pre-fix, sailc's SIR collapses the slice equality all the way to:
//   icmp_eq (%0, %1)
// i.e. compares the whole 128-bit values instead of the selected lanes.

default Order dec

$include <prelude.sail>
register UB : range(0, 15)
register I : range(0, 7)

val branchy_eq : (bits(128), bits(128)) -> bit
function branchy_eq(a, b) = {
  let a_lo : range(0, 112) = if UB == 7 then I * 16 else I * 8;
  let b_lo : range(0, 80) = if UB == 7 then 80 else 40;
  if UB == 7 then {
    let lhs : bits(16) = a[(a_lo + 15) .. a_lo];
    let rhs : bits(16) = b[(b_lo + 15) .. b_lo];
    if lhs == rhs then bitone else bitzero
  } else {
    let lhs : bits(8) = a[(a_lo + 7) .. a_lo];
    let rhs : bits(8) = b[(b_lo + 7) .. b_lo];
    if lhs == rhs then bitone else bitzero
  }
}

val main : unit -> unit

function main() = {
  let a : bits(128) = 0x00000000000000000073257325003a25;
  let b : bits(128) = 0x00006962732f7273752f3a6e6962732f;
  UB = 15;
  I = 1;
  print_endline(hex_str(unsigned(branchy_eq(a, b))))
}

// EXPECT:
// 0x1
