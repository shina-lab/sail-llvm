// Indentation helper that builds a string of spaces inside a
// while loop. Exercises mutable string concatenation against a
// constant literal in a tight loop.

default Order dec

$include <prelude.sail>
function indent(level : int) -> string = {
  var s : string = "";
  var i : int = 0;
  while i < level do {
    s = s ^ "  ";
    i = i + 1
  };
  s
}

function show(level : int, msg : string) -> unit =
  print_endline(indent(level) ^ msg)

val main : unit -> unit

function main() = {
  show(0, "root");
  show(1, "child1");
  show(2, "grandchild");
  show(1, "child2");
  show(3, "deeper")
}

// EXPECT:
// root
//   child1
//     grandchild
//   child2
//       deeper
