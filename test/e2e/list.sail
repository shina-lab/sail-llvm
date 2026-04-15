// Proper list(int) lowering. Previously Cons / Nil / head / tail
// silently lowered to constant zero, so the program "ran" but every
// answer was wrong with no diagnostic. The runtime now provides
// honest cons-cell helpers and the SIR builder routes the standard
// list builtins to them.

default Order dec

$include <prelude.sail>
// Recursive sum over a list of ints. Exercises is_empty / head /
// tail and the runtime list_length helper.
function sum_list(xs : list(int)) -> int =
  if is_empty(xs) then 0
  else head(xs) + sum_list(tail(xs))

// Reverse a list (tail-recursive helper).
function rev_into(acc : list(int), xs : list(int)) -> list(int) =
  if is_empty(xs) then acc
  else rev_into(Cons(head(xs), acc), tail(xs))

function reverse_list(xs : list(int)) -> list(int) =
  rev_into(Nil(), xs)

// Build the list 5 :: 4 :: 3 :: 2 :: 1 :: nil.
function build5() -> list(int) =
  Cons(5, Cons(4, Cons(3, Cons(2, Cons(1, Nil())))))

val main : unit -> unit

function main() = {
  let xs : list(int) = build5();
  print_int(list_length(xs));     // 5
  print_int(sum_list(xs));        // 15
  print_int(head(xs));            // 5  (built head-first)
  print_int(head(tail(xs)));      // 4
  let ys : list(int) = reverse_list(xs);
  print_int(list_length(ys));     // 5
  print_int(head(ys));            // 1  (reversed)
  print_int(head(tail(ys)));      // 2
  // Empty list
  let zs : list(int) = Nil();
  print_int(list_length(zs));     // 0
  print_int(sum_list(zs))         // 0
}

// EXPECT:
// 5
// 15
// 5
// 4
// 5
// 1
// 2
// 0
// 0
