// String literal pattern in match. Previously fell through to the
// test_pattern default case (return 0) so every arm with a string
// literal pattern always failed and only the wildcard ran.

default Order dec

$include <prelude.sail>
function classify(s : string) -> int =
  match s {
    "hello" => 1,
    "world" => 2,
    ""      => 0,
    _       => 99
  }

val main : unit -> unit

function main() = {
  print_int(classify("hello"));
  print_int(classify("world"));
  print_int(classify(""));
  print_int(classify("xyz"))
}

// EXPECT:
// 1
// 2
// 0
// 99
