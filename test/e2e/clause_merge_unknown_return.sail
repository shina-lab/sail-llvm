// Implicit-clause function with no return annotation and no val spec.
// merge_clauses synthesises a single match-dispatched function whose
// global Type carries an Unknown return (no clause provided one), and
// enqueue_from_signature was lowering Unknown -> Unit by default. The
// spec landed in the cache with ret=Unit BEFORE any call site could
// fix it via the call-path's infer_body_return_type, so every call
// site hit the cache with ret=Unit and the body's value was silently
// dropped — `area(Circle(5))` returned 0 instead of 75.
//
// Two-part fix:
//   * sir_specialize: enqueue_from_signature now accepts an optional
//     ret_override and uses it when the declared return collapsed to
//     Unit.
//   * sir_build: compile_module pre-infers the return type via
//     infer_body_return_type for every monomorphic root whose global
//     return is Unknown and threads it through enqueue_from_signature.
//   * The body-inference walker also tries the RHS of an arithmetic
//     Call when the LHS infers to Unit, so a literal operand inside
//     `r * r * 3` (where `r` is bound by a constructor pattern, not
//     a function param) still tells us the result kind.
//
// Adjacent variants in this test:
//   * Constructor pattern with single field          (Circle / Square)
//   * Constructor pattern with tuple payload         (Rect)
//   * Block body that returns a value via let        (Square)

default Order dec

$include <prelude.sail>
union shape = {
  Circle : int,
  Square : int,
  Rect : (int, int)
}

function area(Circle(r)) = r * r * 3
function area(Square(s)) = { let q = s * s in q }
function area(Rect(w, h)) = w * h

val main : unit -> unit

function main() = {
    print_int(area(Circle(5)));   // 75
    print_int(area(Square(4)));   // 16
    print_int(area(Rect(3, 7)))   // 21
}

// EXPECT:
// 75
// 16
// 21
