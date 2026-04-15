default Order dec

$include <prelude.sail>
struct Point = {
  x : int,
  y : int,
}

function origin() -> Point = struct {
  x = 0,
  y = 0,
}

function shift(p : Point, dx : int, dy : int) -> Point = struct {
  x = p.x + dx,
  y = p.y + dy,
}

function with_x(p : Point, nx : int) -> Point = { p with x = nx }

val main : unit -> unit

function main() = {
  let o = origin();
  print_int(o.x);
  print_int(o.y);
  let p = shift(o, 3, 4);
  print_int(p.x);
  print_int(p.y);
  let q = shift(p, 10, 20);
  print_int(q.x);
  print_int(q.y);
  let r = with_x(q, 100);
  print_int(r.x);
  print_int(r.y)
}

// EXPECT:
// 0
// 0
// 3
// 4
// 13
// 24
// 100
// 24
