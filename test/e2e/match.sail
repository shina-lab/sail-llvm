default Order dec

$include <prelude.sail>
function classify(n : int) -> int =
  match n {
    0 => 100,
    1 => 200,
    2 => 300,
    other => other * 10
  }

function quadrant(p : (int, int)) -> int =
  match p {
    (0, 0) => 0,
    (x, y) if x > 0 & y > 0 => 1,
    (_, _) => 9
  }

val main : unit -> unit

function main() = {
  print_int(classify(0));
  print_int(classify(1));
  print_int(classify(2));
  print_int(classify(7));
  print_int(quadrant((0, 0)));
  print_int(quadrant((3, 5)));
  print_int(quadrant((-1, 1)))
}

// EXPECT:
// 100
// 200
// 300
// 70
// 0
// 1
// 9
