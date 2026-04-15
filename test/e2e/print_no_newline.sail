// print() and prerr() — newline-less variants of print_endline /
// prerr_endline. Previously not implemented as builtins so any
// reference to them was an undefined linker symbol.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  print("hello");
  print(", ");
  print("world");
  print_endline("");
  print("a"); print("b"); print("c");
  print_endline("")
}

// EXPECT:
// hello, world
// abc
