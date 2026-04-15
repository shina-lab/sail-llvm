// Nested struct field assignment: \`outer.inner.field = value\`.
// The Field-LHS handler only matched a Var base, so any chain of
// two-or-more dots fell through and the assignment was dropped.

default Order dec

$include <prelude.sail>
struct Inner = { x : int, y : int }
struct Outer = { tag : int, inner : Inner }
register state : Outer

val main : unit -> unit

function main() = {
  state = struct { tag = 1, inner = struct { x = 0, y = 0 } };
  state.inner.x = 100;
  state.inner.y = 200;
  print_int(state.tag);
  print_int(state.inner.x);
  print_int(state.inner.y);
  // Update tag too, then read everything back.
  state.tag = 99;
  print_int(state.tag);
  print_int(state.inner.x);
  print_int(state.inner.y)
}

// EXPECT:
// 1
// 100
// 200
// 99
// 100
// 200
