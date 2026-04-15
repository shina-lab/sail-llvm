// Implicit-clause function whose body is a `[a, b, c]` vector
// literal silently produced a Unit-returning function. The pre-
// inference walker resolves the constructor-pattern bindings to
// int via bind_pattern_for_inference, but the body itself is an
// ExprKind::Vector and infer_body_return_type had no Vector case
// — it bottomed out at the default Unit. The cache pinned ret=Unit
// before any callsite looked it up, so vector reads on the result
// returned 0.
//
// Fix: infer_body_return_type now handles ExprKind::Vector by
// recursing into the first child for the element type and wrapping
// the result in a `n`-element vector SType. Empty literals stay
// at Unit.
//
// Adjacent variants:
//   * vector of int from a tuple ctor binding;
//   * vector of int from individual ctor binding (single payload);
//   * vector of bits from ctor binding to verify the element type
//     comes through.

default Order dec

$include <prelude.sail>
union pkt = {
  Three : (int, int, int),
  Single : int,
  Bits3 : (bits(8), bits(8), bits(8))
}

function as_vec(Three(a, b, c)) = [a, b, c]

function as_repeat(Single(n)) = [n, n, n]

function as_bytes(Bits3(a, b, c)) = [a, b, c]

val main : unit -> unit

function main() = {
    let v = as_vec(Three(10, 20, 30));
    print_int(v[0]); print_int(v[1]); print_int(v[2]);

    let r = as_repeat(Single(7));
    print_int(r[0]); print_int(r[1]); print_int(r[2]);

    let b = as_bytes(Bits3(0xAA, 0xBB, 0xCC));
    print_bits(b[0]); print_bits(b[1]); print_bits(b[2])
}

// EXPECT:
// 10
// 20
// 30
// 7
// 7
// 7
// 0xAA
// 0xBB
// 0xCC
