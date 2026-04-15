// Struct pattern matching: `match p { struct { x = 0, y = _ } => ... }`.
// Previously fell through to the default case in test_pattern, so
// every struct pattern matched and only the first arm ever ran.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }

function classify(p : Pt) -> int =
  match p {
    struct { x = 0, y = 0 } => 0,
    struct { x = 0, y = _ } => 1,
    struct { x = _, y = 0 } => 2,
    struct { x = a, y = b } => a + b
  }

val main : unit -> unit

function main() = {
  print_int(classify(struct { x = 0, y = 0 }));
  print_int(classify(struct { x = 0, y = 5 }));
  print_int(classify(struct { x = 7, y = 0 }));
  print_int(classify(struct { x = 3, y = 4 }))
}

// EXPECT:
// 0
// 1
// 2
// 7
