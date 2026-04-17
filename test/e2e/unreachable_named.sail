// `unreachable` — Sail's "this branch can never fire" marker.
// sema lists it; a user program should be able to call it.
// At runtime we should abort with a message.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function classify(x : int) -> int = {
  if x > 0 then 1
  else if x < 0 then -1
  else if x == 0 then 0
  else unreachable()
}

function main() = {
  print_int(classify(5));    // 1
  print_int(classify(-3));   // -1
  print_int(classify(0))     // 0
}

// EXPECT:
// 1
// -1
// 0
