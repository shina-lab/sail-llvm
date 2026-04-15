// Implicit-clause function whose body is a `unsigned(b)` (or any
// other bits→int cast) on a constructor-pattern binding returned 0
// for every input. The pre-inference walked the merged Match body
// and resolved `b` to FBits via the constructor-pattern binder, but
// the body itself (`Call unsigned(b)`) is a Call whose name doesn't
// match any of the inference walker's existing categories: not an
// arith/cmp op, not a union ctor, not a unary neg, not a `@`, and
// `unsigned` is registered as an overload set rather than a regular
// global function. The walker fell through to Unit, the spec was
// cached at ret=Unit, and every callsite dropped the body's value.
//
// Fix: infer_body_return_type's Call case now hardcodes the four
// bits→int cast names (`unsigned`, `signed`, `sail_unsigned`,
// `sail_signed`) to return FInt 64 — these are the prelude builtin
// names the runtime exports and the only ones a clause body in
// real Sail uses for the bits→int conversion. Combined with the
// existing constructor-pattern binding walker, a clause body shaped
// `unsigned(b)` reports the right return type before any callsite
// hits the cache.
//
// Adjacent variants:
//   * unsigned() over different payload widths (8-bit, 16-bit);
//   * signed() over a small bits payload that's the high bit set;
//   * mixed unsigned + arith body so the FInt 64 propagates through
//     the existing arith inference.

default Order dec

$include <prelude.sail>
union pkt = {
  B8 : bits(8),
  B16 : bits(16)
}

function val_of(B8(b))  = unsigned(b)
function val_of(B16(b)) = unsigned(b)

function as_signed(B8(b))  = signed(b)
function as_signed(B16(b)) = signed(b)

// `unsigned` plus arith on the result.
function shift_in(B8(b))  = unsigned(b) * 256
function shift_in(B16(b)) = unsigned(b)

val main : unit -> unit

function main() = {
    print_int(val_of(B8(0x42)));        // 66
    print_int(val_of(B16(0x1234)));     // 4660
    print_int(val_of(B8(0xFF)));        // 255
    print_int(as_signed(B8(0x80)));     // -128
    print_int(as_signed(B8(0x7F)));     // 127
    print_int(as_signed(B16(0xFFFF)));  // -1
    print_int(shift_in(B8(0x12)));      // 4608
    print_int(shift_in(B16(0xABCD)))    // 43981
}

// EXPECT:
// 66
// 4660
// 255
// -128
// 127
// -1
// 4608
// 43981
