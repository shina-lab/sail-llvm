// `[| ... |]` list literal syntax. The parser desugars these into
// nested Cons calls at parse time, terminating with Nil(), so the
// rest of the pipeline sees the same shape as a hand-written
// `Cons(1, Cons(2, ... Nil()))` chain.

default Order dec

$include <prelude.sail>
function sum(xs : list(int)) -> int =
  match xs {
    Nil()      => 0,
    Cons(h, t) => h + sum(t)
  }

function len(xs : list(int)) -> int =
  match xs {
    Nil()      => 0,
    Cons(_, t) => 1 + len(t)
  }

val main : unit -> unit

function main() = {
  // Non-empty literal — first element is the list head.
  let a : list(int) = [| 10, 20, 30, 40 |];
  print_int(len(a));         // 4
  print_int(sum(a));          // 100
  print_int(head(a));         // 10
  print_int(head(tail(a)));   // 20

  // Empty literal.
  let b : list(int) = [||];
  print_int(len(b));          // 0
  print_int(sum(b));          // 0

  // Single-element literal.
  let c : list(int) = [| 42 |];
  print_int(len(c));          // 1
  print_int(head(c));         // 42

  // Mixed with `::`. The literal is the tail and `::` prepends.
  let d : list(int) = 1 :: 2 :: [| 3, 4, 5 |];
  print_int(len(d));          // 5
  print_int(sum(d))           // 15
}

// EXPECT:
// 4
// 100
// 10
// 20
// 0
// 0
// 1
// 42
// 5
// 15
