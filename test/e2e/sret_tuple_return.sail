// Tests that functions returning tuples with >2 elements
// correctly return all values via the sret calling convention.
// Without the sret fix, LLVM and C disagree on how to return
// >2-element structs, causing all-zero or garbage results.

default Order dec

$include <prelude.sail>
val quad : int -> (int, int, int, int)
function quad(x) = match x {
  0 => (10, 20, 30, 40),
  1 => (100, 200, 300, 400),
  _ => (0, 0, 0, 0),
}

val triple : int -> (int, int, int)
function triple(x) = match x {
  0 => (1, 2, 3),
  _ => (4, 5, 6),
}

val main : unit -> unit

function main() = {
  let (a, b, c, d) = quad(0);
  print_int(a); print_int(b); print_int(c); print_int(d);
  let (e, f, g, h) = quad(1);
  print_int(e); print_int(f); print_int(g); print_int(h);
  let (i, j, k) = triple(0);
  print_int(i); print_int(j); print_int(k);
  let (l, m, n) = triple(1);
  print_int(l); print_int(m); print_int(n)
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
// 1
// 2
// 3
// 4
// 5
// 6
