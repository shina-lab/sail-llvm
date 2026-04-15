// Polymorphic function returning a tuple containing bits('n).
// Same shape sail-x86 uses for ALU helpers like alu_compute,
// where the second tuple field signals "should write back". The
// SIR builder used to leave the spec's return type at the
// declared default (bits(64) for the polymorphic 'n) even when
// the body produced bits(N) for the call-site N, and the Ret
// path silently emitted ret undef on the type mismatch — the
// caller would extract garbage. Fixed by post-build prefer-
// body-tuple-shape rule mirroring the existing FInt-vs-FBits
// rule.

default Order dec

$include <prelude.sail>
val compute : forall 'n. (bits('n), bits('n)) -> (bits('n), bool)
function compute(a, b) = (a + b, true)

val main : unit -> unit

function main() = {
  let (r, w) = compute(0x10 : bits(8), 0x20 : bits(8));
  print_int(unsigned(r));
  print_int(if w then 1 else 0)
}

// EXPECT:
// 48
// 1
