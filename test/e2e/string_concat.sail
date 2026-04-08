// String concatenation via the ^ operator. Lowers to a runtime call.

default Order dec

function greet(name : string) -> string =
  "hello, " ^ name

function main() = {
  print_endline(greet("world"));
  print_endline(greet("sail"));
  print_endline("a" ^ "b" ^ "c")
}

// EXPECT:
// hello, world
// hello, sail
// abc
