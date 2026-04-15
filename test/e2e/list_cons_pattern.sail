// `h :: t` cons pattern in match arms. Desugars to the same
// Constructor pattern shape that `Cons(h, t)` produces, so the IR
// builder's existing list-pattern walk handles both. Right-
// associative — `x :: y :: rest` matches a list of length >= 2.

default Order dec

$include <prelude.sail>
// Sum via `::` pattern.
function sum(xs : list(int)) -> int =
  match xs {
    [||]    => 0,
    h :: t  => h + sum(t)
  }

// First two elements (or -1 if shorter than 2).
function pair_sum_or(xs : list(int), def : int) -> int =
  match xs {
    a :: b :: _ => a + b,
    _           => def
  }

// Skip the first element. Returns Nil for an empty list.
function rest(xs : list(int)) -> list(int) =
  match xs {
    Nil()  => Nil(),
    _ :: t => t
  }

val main : unit -> unit

function main() = {
  let a : list(int) = [| 10, 20, 30, 40 |];
  print_int(sum(a));                    // 100
  print_int(pair_sum_or(a, -1));        // 30  (10 + 20)
  let b : list(int) = [| 7 |];
  print_int(pair_sum_or(b, -1));        // -1  (only one element)
  let c : list(int) = [||];
  print_int(pair_sum_or(c, -1));        // -1
  // rest of [10,20,30] should sum to 50
  let d : list(int) = [| 10, 20, 30 |];
  print_int(sum(rest(d)));              // 50
  // rest of empty is empty
  print_int(sum(rest(c)))               // 0
}

// EXPECT:
// 100
// 30
// -1
// -1
// 50
// 0
