// Sail allows a function and a variable to share the same name because
// they live in separate namespaces.  The compiler must disambiguate
// based on context: a bare name used as a value resolves to the
// variable, while a call resolves to the function.

default Order dec

$include <prelude.sail>
function foo() -> int = 42

function bar(x : int) -> int = x + 1

val main : unit -> unit

function main() = {
  let foo : int = 7;
  print_int(foo);          // 7   — variable
  print_int(foo());        // 42  — function call

  let bar : int = 100;
  print_int(bar);          // 100 — variable
  print_int(bar(bar))      // 101 — function called with variable
}

// EXPECT:
// 7
// 42
// 100
// 101
