// Regression: single-index bitvector slice `b[i]` produces a scalar
// `bit` value — sign_extend applied to it must broadcast the bit to
// all lanes, same as sign_extend(bitone)/sign_extend(bitzero).
//
// sail-llvm previously fixed the bit-literal case (bitone/bitzero) by
// lowering them as FBits(1). This test covers the companion case:
// sail-x86's `w[os - 1]` in IMUL's CF/OF computation, which is a
// dynamic bit index. If that extraction lowers as FInt(64), the
// subsequent sign_extend falls through as an identity op and the
// flag-mask computation silently returns `1` instead of the expected
// 0xFF..FF broadcast — flipping IMUL's overflow flag and cascading
// into a multi-cycle drift during Linux boot.

default Order dec

$include <prelude.sail>

// Single-index slice: b[i] returns scalar bit, not bits(1).
val extract_top : bits(64) -> bit
function extract_top(b) = b[63]

val extend_top : bits(64) -> bits(64)
function extend_top(b) = sign_extend(extract_top(b))

val main : unit -> unit

function main() = {
  print_bits(extend_top(0x0000000000000000));
  print_bits(extend_top(0x7FFFFFFFFFFFFFFF));
  print_bits(extend_top(0x8000000000000000));
  print_bits(extend_top(0xFFFFFFFFFFFFFFFF))
}

// EXPECT:
// 0x0000000000000000
// 0x0000000000000000
// 0xFFFFFFFFFFFFFFFF
// 0xFFFFFFFFFFFFFFFF
