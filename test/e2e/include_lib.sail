// Test $include <...> for Sail standard library files.
// The $include <option.sail> brings in the `option` type definition
// from the Sail standard library.

default Order dec

$include <option.sail>

function main() -> unit = {
  let x : option(int) = Some(42);
  match x {
    Some(v) => print_int(v),
    None()  => print_int(0)
  }
}

// EXPECT:
// 42
