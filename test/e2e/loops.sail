default Order dec

$include <prelude.sail>
function sum_iter(n : int) -> int = {
  var s : int = 0;
  var i : int = 1;
  while i <= n do {
    s = s + i;
    i = i + 1
  };
  s
}

function sum_foreach(n : int) -> int = {
  var s : int = 0;
  foreach (i from 1 to n) {
    s = s + i
  };
  s
}

val main : unit -> unit

function main() = {
  print_int(sum_iter(10));
  print_int(sum_iter(100));
  print_int(sum_foreach(10));
  print_int(sum_foreach(100))
}

// EXPECT:
// 55
// 5050
// 55
// 5050
