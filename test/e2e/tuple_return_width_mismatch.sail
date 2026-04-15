// Tests that a function returning a tuple whose internal match
// slot uses a wider type than the declared return type still
// returns the correct values. This catches the bug where
// `ret {b32, b32, b32, b32} (%val_of_type_{b64,b64,b64,b64})`
// produced `ret undef` because the struct types didn't match.

default Order dec

$include <prelude.sail>
val compute : int -> (int, int, int, int)
function compute(x) = match x {
  0 => (10, 20, 30, 40),
  1 => (100, 200, 300, 400),
  _ => (0, 0, 0, 0),
}

val main : unit -> unit

function main() = {
  let (a, b, c, d) = compute(0);
  print_int(a);
  print_int(b);
  print_int(c);
  print_int(d);
  let (e, f, g, h) = compute(1);
  print_int(e);
  print_int(f);
  print_int(g);
  print_int(h)
}

// EXPECT:
// 10
// 20
// 30
// 40
// 100
// 200
// 300
// 400
