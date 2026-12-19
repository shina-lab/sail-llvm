default Order dec
$include <prelude.sail>

struct Window('a : Int, 'b : Int), 'a > 0 & 'b > 0 = {
  flag : bit,
  data : bits('b),
  tag : bits('a)
}

val inspect : forall 'x 'y, 'x > 0 & 'y > 0. (implicit('x), implicit('y), Window('x, 'y)) -> unit
function inspect(x, y, w) = {
  print_int(x);
  print_int(y);
  print_int(length(w.tag));
  print_int(length(w.data));
  print_int(unsigned(w.data['y - 1]))
}

val main : unit -> unit
function main() = {
  let w : Window(4, 128) = struct { flag = 0b1, data = sail_ones(128), tag = 0xf };
  inspect(w)
}

// EXPECT:
// 4
// 128
// 4
// 128
// 1
