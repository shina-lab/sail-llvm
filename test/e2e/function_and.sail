// Mutually recursive function groups via `function f and g`. Real
// Sail uses this to declare two or more functions whose bodies
// reference each other. The parser previously bailed at the
// `and` keyword.
//
// We desugar each `and <name>(args) = body` continuation into a
// separate FunDef pushed into pending_decls_ — the parse() loop
// drains them as if the user had written `function and ` as
// independent decls. Sema and codegen don't need to know they
// belonged to the same source group.

default Order dec

$include <prelude.sail>
function is_even(n : int) -> bool =
  if n <= 0 then true else is_odd(n - 1)
and is_odd(n : int) -> bool =
  if n <= 0 then false else is_even(n - 1)

function classify(n : int) -> int =
  if is_even(n) then 0 else 1
and double_classify(n : int) -> int =
  classify(n) * 2

val main : unit -> unit

function main() = {
  print_int(if is_even(0) then 1 else 0);   // 1
  print_int(if is_even(7) then 1 else 0);   // 0
  print_int(if is_even(10) then 1 else 0);  // 1
  print_int(if is_odd(11) then 1 else 0);   // 1
  print_int(classify(4));                    // 0
  print_int(classify(5));                    // 1
  print_int(double_classify(4));             // 0
  print_int(double_classify(5))              // 2
}

// EXPECT:
// 1
// 0
// 1
// 1
// 0
// 1
// 0
// 2
