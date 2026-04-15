// A user `function neg(true) = false; function neg(false) = true`
// silently produced the wrong result: `neg(true)` returned `true`
// because the SIR builder's Call lowering intercepted the bare name
// `neg` as the integer-negation builtin BEFORE checking whether the
// program defined a user function with that name. The builtin
// lowered the bool literal as `Neg i64 1` -> -1, and the surrounding
// `if neg(true)` then truthiness-tested -1 to true.
//
// The same shape applies to `not` / `not_bool` (boolean negation
// builtins) — a user-defined `not(...)` could be silently shadowed.
//
// Fix: the unary `neg` / `not` / `not_bool` builtin handlers in the
// Call lowering now check `user_function(name)` first and fall
// through to the user-call path when the program defines its own
// version. The integer-negation / bool-negation paths only fire
// when no user function with that name exists.
//
// Adjacent variants:
//   * neg(true)/neg(false) overload of the int negation builtin;
//   * not(true)/not(false) overload of the bool negation builtin;
//   * a third pair to confirm the int negation still works for
//     callsites that don't shadow it.

default Order dec

$include <prelude.sail>
function neg(true)  = false
function neg(false) = true

function not(true)  = false
function not(false) = true

function int_neg(n : int) -> int = -n

val main : unit -> unit

function main() = {
    print_endline(if neg(true) then "T" else "F");    // F
    print_endline(if neg(false) then "T" else "F");   // T

    print_endline(if not(true) then "T" else "F");    // F
    print_endline(if not(false) then "T" else "F");   // T

    print_int(int_neg(7));      // -7
    print_int(int_neg(0 - 3))   // 3
}

// EXPECT:
// F
// T
// F
// T
// -7
// 3
