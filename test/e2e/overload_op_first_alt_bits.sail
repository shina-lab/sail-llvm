// Two sema regressions that snuck in while overload handling was
// being pulled from sir_build into sema. Both mirror concrete
// failures from sail-x86 (paging.sail:108, insn_simd.sail:389).
//
// Regression 1: when `overload operator - = {...}` has a
// bits-returning first alt, sema used to adopt that alt's return
// type for every call to `-`, ignoring the caller's arg types.
// A (int, int) call then carried `bits` through to the caller's
// parameter type check and got flagged as a mismatch. Fixed by
// skipping the adoption when the overload name is also in globals
// (i.e. operator names pre-registered by kOps) — sir_build's
// inline arith fallback re-resolves by arg kind.
//
// Regression 2: `(a @ b) << k` where a, b are bits with typevar
// widths used to be typed as int. The @ narrowing skips typevar-
// width operands (leaving the result Unknown), and the shift-op
// arith-narrowing then fell back to the rhs operand's type when
// the lhs wasn't concrete — but shifts always return the lhs's
// type, never the rhs's. Fixed by dropping the rhs fallback.

default Order dec

$include <prelude.sail>

val sub_vec : forall 'n. (bits('n), bits('n)) -> bits('n)
val sub_vec_int : forall 'n. (bits('n), int) -> bits('n)
overload operator - = {sub_vec, sub_vec_int}

val identity_int : int -> int
function identity_int(x) = x

val walk : int -> int
function walk(level) = identity_int(level - 1)

val pair_shl : forall 'n, 'n > 0. (bits('n), bits('n), int) -> bits(2 * 'n)
function pair_shl(a, b, k) = (a @ b) << k

val main : unit -> unit

function main() = {
  print_int(walk(10));
  let r : bits(8) = pair_shl(0x3 : bits(4), 0x5 : bits(4), 2);
  print_bits(r)
}

// EXPECT:
// 9
// 0xD4
