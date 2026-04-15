// String equality and inequality. Previously fell through to integer
// icmp on pointer values, returning 1 (or 0) by accident.

default Order dec

$include <prelude.sail>
function classify(s : string) -> int = {
  if s == "hello" then 1
  else if s == "world" then 2
  else if s != "" then 3
  else 0
}

val main : unit -> unit

function main() = {
  print_int(classify("hello"));
  print_int(classify("world"));
  print_int(classify("xx"));
  print_int(classify(""))
}

// EXPECT:
// 1
// 2
// 3
// 0
