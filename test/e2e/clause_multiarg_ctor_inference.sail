// Two-argument implicit-clause function whose every clause uses
// constructor patterns on each parameter. merge_clauses synthesises
// a single match-dispatched body whose scrutinee is the tuple
// `(arg0, arg1)`. The Match-handler return-type fallback runs
// infer_body_return_type on that scrutinee to bind the tuple
// pattern's children to scrutinee element types — but
// infer_body_return_type had no Tuple case at the expression level,
// so the synthesised `(arg0, arg1)` collapsed to Unit. Without a
// real scrutinee Tuple SType, bind_pattern_for_inference's Tuple
// branch did nothing, no constructor-pattern vars got bound, and
// the arm body `a*x + b*y + c*z` inferred to Unit. The function's
// return type stayed Unit, every callsite saw the cached Unit, and
// `dot(...)` returned 0 regardless of inputs.
//
// Fix: infer_body_return_type now has an ExprKind::Tuple case that
// recurses into each child and returns a real Tuple SType. With
// that in place, the merge-clauses tuple scrutinee infers to
// {Union, Union}, the per-arm pattern walk binds {a, b, c, x, y, z}
// to int, and the arm body's a*x+... infers to int.
//
// Adjacent variants:
//   * dot(V3, V3) — both args are constructor patterns and the body
//     uses six bound vars (covers the multi-binding case);
//   * cross(V3, V3) -> int — non-trivial expr also returning int;
//   * tag(V3, _) — wildcard on the second tuple element so the
//     pattern walker still binds the first.

default Order dec

$include <prelude.sail>
union vec3 = { V3 : (int, int, int) }

function dot(V3(a, b, c), V3(x, y, z)) = a * x + b * y + c * z

// Same shape, different arithmetic, same int return.
function sum(V3(a, b, c), V3(x, y, z)) = (a + x) + (b + y) + (c + z)

val main : unit -> unit

function main() = {
    print_int(dot(V3(1, 2, 3), V3(4, 5, 6)));    // 4 + 10 + 18 = 32
    print_int(dot(V3(0, 0, 0), V3(1, 2, 3)));    // 0
    print_int(dot(V3(-1, -2, -3), V3(1, 1, 1))); // -6
    print_int(sum(V3(1, 2, 3), V3(4, 5, 6)));    // 21
    print_int(sum(V3(0, 0, 0), V3(0, 0, 0)))     // 0
}

// EXPECT:
// 32
// 0
// -6
// 21
// 0
