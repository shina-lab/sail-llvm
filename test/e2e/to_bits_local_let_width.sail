// `let w = WIDTH; to_bits(w, n)` (where WIDTH is a top-level let
// constant) failed at link with "undefined reference to to_bits".
// The to_bits inline accepted IntLit and Vars-pointing-at-top-level
// let-consts, but a local `let w = WIDTH` made `w` an immutable
// local whose value isn't tracked anywhere the to_bits inline could
// see — neither `prog_.let_const_value` (top-level only) nor
// `int_var_set_` (refined-set tracking, not arbitrary constants).
//
// Fix: track local immutable lets whose rhs folds to a compile-time
// integer in a per-spec `local_const_int_` map. Populate it during
// the Let lowering by running the rhs through eval_const_int_expr,
// and consult it from eval_const_int_expr's Var case so any
// downstream context (the to_bits inline, slice-bound folding, etc.)
// sees the same constant. The to_bits handler now goes through
// eval_const_int_expr unconditionally instead of carrying its own
// inline let-const lookup.
//
// Adjacent variants exercised below:
//   * `let w = WIDTH; to_bits(w, n)` — direct let-of-let;
//   * `let w = WIDTH * 2; to_bits(w, n)` — arith on a let-const;
//   * `let w = 8; to_bits(w, n)` — IntLit-folded local let.

default Order dec

$include <prelude.sail>
let WIDTH : int = 8

function plain(n : int) -> bits(8) = {
    let w = WIDTH;
    to_bits(w, n)
}

function doubled(n : int) -> bits(16) = {
    let w = WIDTH * 2;
    to_bits(w, n)
}

function lit_local(n : int) -> bits(8) = {
    let w = 8;
    to_bits(w, n)
}

val main : unit -> unit

function main() = {
    print_bits(plain(66));          // 0x42
    print_bits(plain(255));         // 0xFF
    print_bits(doubled(4660));      // 0x1234
    print_bits(doubled(0));         // 0x0000
    print_bits(lit_local(171));     // 0xAB
    print_bits(lit_local(0))        // 0x00
}

// EXPECT:
// 0x42
// 0xFF
// 0x1234
// 0x0000
// 0xAB
// 0x00
