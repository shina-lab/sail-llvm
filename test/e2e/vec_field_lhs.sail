// Vector-of-struct field assignment: \`pts[i].x = value\`. The
// LHS chain is Field(Index(Var)) — three levels deep — which the
// existing Field-LHS handler didn't recognise. Generalised
// update_field_chain to also handle Index nodes in the chain so
// any combination of nested Field/Index walks correctly.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }
register pts : vector(3, dec, Pt)

val main : unit -> unit

function main() = {
  pts[0] = struct { x = 1, y = 2 };
  pts[1] = struct { x = 3, y = 4 };
  pts[2] = struct { x = 5, y = 6 };
  // Single-field update on a vector element.
  pts[1].x = 99;
  print_int(pts[1].x);
  print_int(pts[1].y);
  // Sibling element unchanged.
  print_int(pts[0].x);
  print_int(pts[2].y)
}

// EXPECT:
// 99
// 4
// 1
// 6
