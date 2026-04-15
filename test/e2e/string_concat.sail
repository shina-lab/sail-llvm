// String concatenation via the ^ operator. Lowers to a runtime call.

default Order dec

$include <prelude.sail>
function greet(name : string) -> string =
  "hello, " ^ name

val main : unit -> unit

function main() = {
  print_endline(greet("world"));
  print_endline(greet("sail"));
  print_endline("a" ^ "b" ^ "c")
}

// EXPECT:
// hello, world
// hello, sail
// abc
