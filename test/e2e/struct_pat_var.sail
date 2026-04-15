// Struct pattern matching with bound variables that get used
// in the arm body via string concatenation. The struct field
// patterns mix literal-zero with var-binds, and the bound vars
// flow into dec_str() inside the arm bodies.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }

function describe(p : Pt) -> string =
  match p {
    struct { x = 0, y = 0 } => "origin",
    struct { x = a, y = 0 } => "x:" ^ dec_str(a),
    struct { x = 0, y = b } => "y:" ^ dec_str(b),
    struct { x = a, y = b } => "(" ^ dec_str(a) ^ "," ^ dec_str(b) ^ ")"
  }

val main : unit -> unit

function main() = {
  print_endline(describe(struct { x = 0, y = 0 }));
  print_endline(describe(struct { x = 5, y = 0 }));
  print_endline(describe(struct { x = 0, y = 7 }));
  print_endline(describe(struct { x = 3, y = 4 }))
}

// EXPECT:
// origin
// x:5
// y:7
// (3,4)
