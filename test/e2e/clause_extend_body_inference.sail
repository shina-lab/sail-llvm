// Implicit-clause function whose body is `zero_extend(N, b)` (or
// `sign_extend(N, b)`) on a constructor-pattern binding silently
// produced a Unit-returning function. The cache pinned ret=Unit
// before any call site looked it up, so every callsite dropped
// the body's value.
//
// The pre-inference walker resolves the bound `b` to FBits via the
// constructor-pattern binder, but the body itself is a Call whose
// name doesn't match arith / cmp / @ / unsigned / dec_str / Cons /
// any of the other hardcoded shapes. fn_global() also comes back
// nullptr because zero_extend is registered as an overload set
// rather than a regular global.
//
// Fix: infer_body_return_type's Call case now hardcodes
// zero_extend / sign_extend / truncate / truncate_lsb (and their
// `sail_*` aliases) when the first arg is a literal int — it reads
// the literal width and returns FBits with exactly that width.
//
// Adjacent variants below cover:
//   * zero_extend with int literal target width (8 -> 16);
//   * sign_extend, same shape, sign-extended payload;
//   * truncate from a wider ctor payload to a narrower width.

default Order dec

$include <prelude.sail>
union pkt = {
  B8 : bits(8),
  B16 : bits(16)
}

function widen_z(B8(b))  = zero_extend(16, b)
function widen_z(B16(b)) = b

function widen_s(B8(b))  = sign_extend(16, b)
function widen_s(B16(b)) = b

function narrow(B8(b))  = b
function narrow(B16(b)) = truncate(b, 8)

val main : unit -> unit

function main() = {
    print_bits(widen_z(B8(0xFF)));         // 0x00FF
    print_bits(widen_z(B8(0x42)));         // 0x0042
    print_bits(widen_z(B16(0xABCD)));      // 0xABCD

    print_bits(widen_s(B8(0xFF)));         // 0xFFFF
    print_bits(widen_s(B8(0x7F)));         // 0x007F

    print_bits(narrow(B8(0xAB)));          // 0xAB
    print_bits(narrow(B16(0xABCD)))        // 0xCD
}

// EXPECT:
// 0x00FF
// 0x0042
// 0xABCD
// 0xFFFF
// 0x007F
// 0xAB
// 0xCD
