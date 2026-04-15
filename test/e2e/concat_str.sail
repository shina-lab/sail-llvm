// Sail prelude function-form aliases for `^` string concat. Real
// specs use `concat_str` and `string_append` interchangeably with
// the operator form; both routes lower to the same runtime helper.

default Order dec

$include <prelude.sail>
function greeting(name : string) -> string =
  concat_str("hello, ", concat_str(name, "!"))

function trio(a : string, b : string, c : string) -> string =
  string_append(string_append(a, b), c)

val main : unit -> unit

function main() = {
  print_endline(greeting("world"));
  print_endline(greeting("sail"));
  print_endline(trio("foo", "-", "bar"));
  // Mix all three forms in one expression: concat_str + ^ + string_append.
  print_endline(concat_str("a", "b") ^ string_append("c", "d"))
}

// EXPECT:
// hello, world!
// hello, sail!
// foo-bar
// abcd
