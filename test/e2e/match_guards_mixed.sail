// Match arms mixing literal patterns, guarded var patterns, and
// wildcards. Order-sensitive: the diagonal arm must be tested
// before the x-axis / y-axis arms because (0, 0) would match
// either arrangement.

default Order dec

$include <prelude.sail>
function check_pair(p : (int, int)) -> string =
  match p {
    (0, 0)              => "origin",
    (a, b) if a == b    => "diagonal",
    (a, b) if a + b == 0 => "anti-diagonal",
    (_, 0)              => "x-axis",
    (0, _)              => "y-axis",
    _                   => "general"
  }

val main : unit -> unit

function main() = {
  print_endline(check_pair((0, 0)));
  print_endline(check_pair((3, 3)));
  print_endline(check_pair((5, -5)));
  print_endline(check_pair((4, 0)));
  print_endline(check_pair((0, 9)));
  print_endline(check_pair((1, 2)))
}

// EXPECT:
// origin
// diagonal
// anti-diagonal
// x-axis
// y-axis
// general
