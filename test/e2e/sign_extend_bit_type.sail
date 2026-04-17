// Regression: sign_extend on a scalar `bit` (not `bits(1)`) must
// produce all-ones for bitone and all-zeros for bitzero. sail-llvm
// currently compiles this as zero-extend — bitone becomes 1 instead
// of 0xFFFFFFFFFFFFFFFF.
//
// sail-x86's `blend(a, b, sel : bit)` in model/branchless.sail uses
// `sign_extend(sel)` to build the select-mask. With this bug, every
// branchless conditional update silently keeps most bits from `a`
// and only copies the LSB from `b`, causing massive spec drift
// against the OCaml-built emulator.
//
// The existing sign_extend_bit.sail covers `bits(1)`, which already
// works. This file specifically exercises the `bit` type.

default Order dec

$include <prelude.sail>

val extend_bit : bit -> bits(64)
function extend_bit(b) = sign_extend(b)

val main : unit -> unit

function main() = {
  print_bits(extend_bit(bitzero));
  print_bits(extend_bit(bitone))
}

// EXPECT:
// 0x0000000000000000
// 0xFFFFFFFFFFFFFFFF
