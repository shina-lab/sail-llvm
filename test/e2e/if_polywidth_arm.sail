// Polymorphic-width if-then-else where the then-arm is a concrete
// narrow Bits and the else-arm is a polymorphic-width call. The
// type checker used to pick the then-arm as the if's result type,
// so the SIR slot was the narrower bits(8) and every wider call
// had its high bytes truncated through the slot. Reproduces the
// sail-x86 read_gpr_ref shape:
//   if os == 8 then bits(8) else read_gpr(idx)  // bits('os)

default Order dec

$include <prelude.sail>
val read_gpr_inner : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), int) -> bits('os)
function read_gpr_inner(os, idx) =
  match os {
    8  => 0xAA,
    16 => 0xBBBB,
    32 => 0xCCCCCCCC,
    64 => 0xDDDDDDDDDDDDDDDD,
  }

val read_gpr_outer : forall 'os, 'os in {8, 16, 32, 64}. (implicit('os), int) -> bits('os)
function read_gpr_outer(os, idx) =
  if os == 8 then 0xEE
  else read_gpr_inner(idx)

val main : unit -> unit

function main() = {
  let a : bits(8)  = read_gpr_outer(0);
  let b : bits(16) = read_gpr_outer(0);
  let c : bits(32) = read_gpr_outer(0);
  let d : bits(64) = read_gpr_outer(0);
  print_bits(a);
  print_bits(b);
  print_bits(c);
  print_bits(d)
}

// EXPECT:
// 0xEE
// 0xBBBB
// 0xCCCCCCCC
// 0xDDDDDDDDDDDDDDDD
