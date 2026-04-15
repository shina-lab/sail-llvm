// Implicit-clause function whose merged body is `match arg { Leaf(n)
// => n, Branch(a, b) => a + b }` returned 0 for every input. The
// match-handler return-type fallback walks each arm body via
// infer_body_return_type, but that walker had no notion of the
// constructor-pattern bindings — `n`, `a`, `b` aren't function
// params, so the Var case fell through to Unit. The match's
// inferred result type stayed Unit, no result slot was allocated,
// and each arm's value was discarded on the join.
//
// Fix: a thin pattern-binding helper (`bind_pattern_for_inference`)
// walks each arm's pattern using the inferred scrutinee type and
// stashes the resulting `var name -> SType` map into a builder
// member that infer_body_return_type's Var case consults first.
// The helper handles Var, Tuple, Constructor (looks up the union
// variant payload types), and `as` patterns. The map is saved and
// restored around each arm so cross-arm leakage can't happen.
//
// Adjacent variants exercised below:
//   * Single-payload constructor whose body is just the bound var
//     (`Leaf(n) => n`).
//   * Tuple-payload constructor whose body adds the two bound vars
//     (`Branch(a, b) => a + b`).
//   * A nullary variant (`Empty() => 0`) so the wildcard fall-through
//     still returns the literal int.

default Order dec

$include <prelude.sail>
union node = {
  Leaf : int,
  Branch : (int, int),
  Empty : unit
}

// Implicit clauses, no return annotation, no val spec — exactly the
// shape that triggers the merge_clauses synthesised match.
function eval(Leaf(n))      = n
function eval(Branch(a, b)) = a + b
function eval(Empty())      = 0

val main : unit -> unit

function main() = {
    print_int(eval(Leaf(7)));        // 7
    print_int(eval(Branch(3, 4)));   // 7
    print_int(eval(Branch(10, 20))); // 30
    print_int(eval(Empty()))         // 0
}

// EXPECT:
// 7
// 7
// 30
// 0
