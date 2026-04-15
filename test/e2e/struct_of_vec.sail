// A struct containing a vector of structs as one of its fields,
// initialised inline at register-init time. The area function
// loops over count elements and sums x*y for each, requiring
// nested field/index access through poly.pts[i].x.

default Order dec

$include <prelude.sail>
struct Point = { x : int, y : int }
struct Polygon = { count : int, pts : vector(4, dec, Point) }

register p : Polygon

function area(poly : Polygon) -> int = {
  var sum : int = 0;
  var i : int = 0;
  while i < poly.count do {
    sum = sum + poly.pts[i].x * poly.pts[i].y;
    i = i + 1
  };
  sum
}

val main : unit -> unit

function main() = {
  p = struct {
    count = 3,
    pts = [
      struct { x = 1, y = 2 },
      struct { x = 3, y = 4 },
      struct { x = 5, y = 6 },
      struct { x = 0, y = 0 }
    ]
  };
  print_int(area(p));
  print_int(p.pts[0].x);
  print_int(p.pts[2].y)
}

// EXPECT:
// 44
// 1
// 6
