// Stack struct that holds its top index alongside its slot vector.
// Exercises field-of-vector-element LHS (\`s.slots[i] = v\`), which
// previously fell through to the no-op default since the Index-LHS
// handler only matched Var bases. Combined with sequential field
// updates and vector reads it covers a real sail-x86-shaped pattern.

default Order dec

$include <prelude.sail>
struct Stack = { top : int, slots : vector(8, dec, int) }
register s : Stack

function push(v : int) -> unit = {
  s.slots[s.top] = v;
  s.top = s.top + 1
}

function pop() -> int = {
  s.top = s.top - 1;
  s.slots[s.top]
}

val main : unit -> unit

function main() = {
  s = struct { top = 0, slots = [0, 0, 0, 0, 0, 0, 0, 0] };
  push(10);
  push(20);
  push(30);
  print_int(pop());
  print_int(pop());
  print_int(pop())
}

// EXPECT:
// 30
// 20
// 10
