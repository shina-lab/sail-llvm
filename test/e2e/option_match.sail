// Tests that option type matching works correctly: Some(v) extracts
// the value and None() takes the alternative path. Catches a bug
// where the option variant enum values (Some=0, None=1) were
// swapped vs the OCaml Sail ABI (None=0, Some=1).

default Order dec

$include <prelude.sail>
function find_value(x : int) -> option(int) = {
  if x > 0 then Some(x * 10)
  else None()
}

val main : unit -> unit

function main() = {
  // Some case
  match find_value(5) {
    Some(v) => print_int(v),   // expect 50
    None()  => print_int(-1),
  };
  // None case
  match find_value(-3) {
    Some(v) => print_int(v),
    None()  => print_int(0),   // expect 0
  };
  // Nested: use in if-let pattern
  let r = find_value(7);
  match r {
    Some(v) => print_int(v),   // expect 70
    None()  => print_int(-1),
  }
}

// EXPECT:
// 50
// 0
// 70
