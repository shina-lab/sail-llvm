default Order dec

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

function main() = {
  let o = origin();
  print_int(o.x);
  print_int(o.y);
  let p = shift(o, 3, 4);
  print_int(p.x);
  print_int(p.y);
  let q = shift(p, 10, 20);
  print_int(q.x);
  print_int(q.y)
}
