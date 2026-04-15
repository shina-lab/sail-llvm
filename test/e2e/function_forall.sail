// `function f forall 'n, 'n >= 0. ...` — inline type scheme on a
// function definition. Real Sail specs sometimes attach the
// quantifier list directly to the function rather than relying on
// a separate val spec. The parser parses and discards the scheme
// (sema picks up parameter / return types from the annotations on
// each Param).

default Order dec

$include <prelude.sail>
function fact forall 'n, 'n >= 0. (n : int) -> int =
  if n <= 1 then 1 else n * fact(n - 1)

function add3 forall 'a 'b 'c, true. (a : int, b : int, c : int) -> int =
  a + b + c

val main : unit -> unit

function main() = {
  print_int(fact(0));    // 1
  print_int(fact(1));    // 1
  print_int(fact(5));    // 120
  print_int(add3(1, 2, 3)) // 6
}

// EXPECT:
// 1
// 1
// 120
// 6
