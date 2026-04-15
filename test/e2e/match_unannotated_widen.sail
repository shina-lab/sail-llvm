// `print_int(match r { Some(v) => v, None() => -1 })` returned 0
// regardless of `r`'s tag. The Match handler determines its result
// type from sema's elaborated `e->type`, but for clause-merged
// functions whose return type is being pre-inferred (so sema didn't
// elaborate every callsite of the merged function), sema leaves the
// match expression's type as Unknown — and the Match handler then
// allocated no result slot, so each arm's value was discarded on the
// join.
//
// Fix: when sema_ty is Unit and we're inside a function body
// (cur_fd_ is set), the Match handler walks the arm bodies via
// infer_body_return_type and picks the widest non-Unit type as
// the result. The same fix also adds:
//   * union_variant_for() to infer_body_return_type's Call case
//     so a clause body of `Some(n)` resolves to the parent union
//     type instead of bottoming out at Unit;
//   * unary `neg` (which is what the parser desugars `-IntLit`
//     into) recurses into its operand, so `-1` infers to int.
//
// Probe construction: `lookup` is an implicit-clause function with
// no return annotation. main() then matches its result through three
// shapes: a string-returning match, another string-returning match,
// and an int-returning match whose second arm is `-1`.

default Order dec

$include <prelude.sail>
union opt = { MySome : int, MyNone : unit }

function lookup(0) = MyNone()
function lookup(n) = MySome(n)

val main : unit -> unit

function main() = {
    let r0 = lookup(0);
    let r1 = lookup(7);
    print_endline(match r0 { MySome(_) => "S", MyNone() => "N" });
    print_endline(match r1 { MySome(_) => "S", MyNone() => "N" });
    print_int(match r1 { MySome(v) => v, MyNone() => -1 });
    print_int(match r0 { MySome(v) => v, MyNone() => -1 })
}

// EXPECT:
// N
// S
// 7
// -1
