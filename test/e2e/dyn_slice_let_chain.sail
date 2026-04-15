// Extension of dyn_slice_const_width: the same constant-width
// dynamic-offset slice failed when the high endpoint went through
// a let binding. `let hi = pos + 7; b[hi..pos]` returned the same
// value regardless of `pos` because the slice handler's pattern
// detector saw `b[Var(hi)..Var(pos)]` and never chased `hi` back
// to its rhs `pos + 7`.
//
// Fix: the slice handler now records every immutable local let's
// rhs Expr* in `local_let_rhs_` and chases let-bound Vars through
// it before running the `lo + N` shape detector. The detector
// itself is unchanged; the chase happens just before it runs.

default Order dec

$include <prelude.sail>
function via_let(b : bits(32), pos : int) -> bits(8) = {
    let hi = pos + 7;
    b[hi..pos]
}

function via_let_word(b : bits(32), pos : int) -> bits(16) = {
    let hi = pos + 15;
    b[hi..pos]
}

function via_double_let(b : bits(32), base : int) -> bits(8) = {
    let lo = base;
    let hi = lo + 7;
    b[hi..lo]
}

val main : unit -> unit

function main() = {
    print_bits(via_let(0xDEADBEEF, 0));     // 0xEF
    print_bits(via_let(0xDEADBEEF, 8));     // 0xBE
    print_bits(via_let(0xDEADBEEF, 16));    // 0xAD
    print_bits(via_let(0xDEADBEEF, 24));    // 0xDE

    print_bits(via_let_word(0xDEADBEEF, 0));   // 0xBEEF
    print_bits(via_let_word(0xDEADBEEF, 16));  // 0xDEAD

    print_bits(via_double_let(0xDEADBEEF, 0));   // 0xEF
    print_bits(via_double_let(0xDEADBEEF, 16))   // 0xAD
}

// EXPECT:
// 0xEF
// 0xBE
// 0xAD
// 0xDE
// 0xBEEF
// 0xDEAD
// 0xEF
// 0xAD
