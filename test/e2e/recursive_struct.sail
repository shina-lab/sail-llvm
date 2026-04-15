// A recursive function that builds up a struct value by
// repeatedly applying an updater. Each level reads the result
// of the recursive call, applies a struct update, and returns
// the new value. Exercises the struct identity propagation
// through deep recursion.

default Order dec

$include <prelude.sail>
struct LinkedList = { head : int, len : int }

function add_one(l : LinkedList) -> LinkedList =
  { l with head = l.head + 1, len = l.len + 1 }

function build(n : int) -> LinkedList = {
  if n == 0 then struct { head = 0, len = 0 }
  else add_one(build(n - 1))
}

val main : unit -> unit

function main() = {
  let l = build(5);
  print_int(l.head);
  print_int(l.len);
  let l2 = build(10);
  print_int(l2.head);
  print_int(l2.len)
}

// EXPECT:
// 5
// 5
// 10
// 10
