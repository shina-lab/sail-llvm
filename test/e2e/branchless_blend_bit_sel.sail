// Exercises the exact `blend` helper from sail-x86
// (model/branchless.sail:88), which selects `a` when sel=bitzero
// and `b` when sel=bitone via sign_extend(sel) as a full-width
// mask. Miscompiled by sail-llvm because sign_extend on `bit` is
// lowered as zero-extend — the mask becomes 0x01 instead of
// 0xFF..FF, so blend(a, b, bitone) returns `a` with only the LSB
// taken from `b`, not `b`.
//
// This is the propagation test for sign_extend_bit_type.sail: even
// if callers never look at sign_extend's result directly, the wrong
// mask silently corrupts every sail-x86 flag/register update that
// goes through blend.

default Order dec

$include <prelude.sail>

val blend : forall 'n, 0 < 'n. (bits('n), bits('n), bit) -> bits('n)
function blend(a, b, sel) = {
  let m : bits('n) = sign_extend(sel);
  (a & ~(m)) | (b & m)
}

val main : unit -> unit

function main() = {
  let a : bits(64) = 0xAAAAAAAAAAAAAAAA;
  let b : bits(64) = 0xBBBBBBBBBBBBBBBB;
  print_bits(blend(a, b, bitzero));
  print_bits(blend(a, b, bitone))
}

// EXPECT:
// 0xAAAAAAAAAAAAAAAA
// 0xBBBBBBBBBBBBBBBB
