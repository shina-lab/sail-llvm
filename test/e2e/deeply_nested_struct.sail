// Three-level nested struct construction in a single inline
// initialiser. The Outer contains two Middles, each Middle
// contains two Inners and an int. Locks in that the
// expected-type push from the StructLit field handler
// propagates correctly through three levels of nesting and
// each inner StructLit identifies the right struct.

default Order dec

$include <prelude.sail>
struct Inner = { a : int, b : int }
struct Middle = { left : Inner, right : Inner, mid : int }
struct Outer = { up : Middle, down : Middle }

val main : unit -> unit

function main() = {
  let o = struct {
    up = struct {
      left = struct { a = 1, b = 2 },
      right = struct { a = 3, b = 4 },
      mid = 100
    },
    down = struct {
      left = struct { a = 5, b = 6 },
      right = struct { a = 7, b = 8 },
      mid = 200
    }
  };
  print_int(o.up.left.a);
  print_int(o.up.left.b);
  print_int(o.up.right.a);
  print_int(o.up.right.b);
  print_int(o.up.mid);
  print_int(o.down.left.a);
  print_int(o.down.right.b);
  print_int(o.down.mid)
}

// EXPECT:
// 1
// 2
// 3
// 4
// 100
// 5
// 8
// 200
