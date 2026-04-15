// `if b then (Y(1), Y(2)) else (N(), N())` returned a tuple whose
// elements were const-zero placeholders instead of the actual union
// values. Sema returned `tuple{?, ?}` for the if expression (Tuple
// of Unknown), which lowered to `Tuple{Unit, Unit}`. The if-handler
// then allocated a `{unit, unit}` slot, the arm tuples were
// extracted and re-stored as zeros, and the caller's match on each
// element saw constant 0 for every variant.
//
// Fix: extend the if-handler's tuple result_ty narrowing logic to
// also fire when the SKind of an element changes (not just when
// the FBits / FInt width differs). The previous fix only handled
// `Tuple{Unit, Unit}` -> `Tuple{i64, b8}` and similar width
// mismatches; the kind-mismatch case (Unit -> Union, etc.) is now
// covered by the same `any_widen` walk.

default Order dec

$include <prelude.sail>
union pkt = { Y : int, N : unit }

function go(b : bool) -> (pkt, pkt) =
    if b then (Y(1), Y(2)) else (N(), N())

function unwrap(p : pkt) -> int = match p { Y(v) => v, N() => -1 }

val main : unit -> unit

function main() = {
    let (a, b) = go(true);
    print_int(unwrap(a)); print_int(unwrap(b));
    let (a2, b2) = go(false);
    print_int(unwrap(a2)); print_int(unwrap(b2))
}

// EXPECT:
// 1
// 2
// -1
// -1
