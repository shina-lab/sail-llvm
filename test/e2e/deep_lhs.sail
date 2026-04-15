// Deeply nested LHS chain Field(Index(Field(Var))). The chain
// walker has to read the parent struct, build a new vector with
// the inner element updated, and then build a new outer struct
// with the new vector field. Also exercises the VecLit emitter
// with aggregate (struct) elements — previously the emitter only
// handled numeric elements and emitted a literal 0 for any
// aggregate, which the assembler rejected.

default Order dec

$include <prelude.sail>
struct Pt = { x : int, y : int }
struct Group = { tag : int, items : vector(3, dec, Pt) }
register g : Group

val main : unit -> unit

function main() = {
  var items : vector(3, dec, Pt) =
    [struct { x = 0, y = 0 },
     struct { x = 0, y = 0 },
     struct { x = 0, y = 0 }];
  items[0] = struct { x = 1, y = 2 };
  items[1] = struct { x = 3, y = 4 };
  items[2] = struct { x = 5, y = 6 };
  g = struct { tag = 0, items = items };
  g.items[1].x = 99;
  print_int(g.items[1].x);
  print_int(g.items[1].y);
  print_int(g.items[0].x);
  print_int(g.items[2].y);
  // Outer field still 0.
  print_int(g.tag)
}

// EXPECT:
// 99
// 4
// 1
// 6
// 0
