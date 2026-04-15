// Test $[...] attribute annotations are silently skipped.

default Order dec

$include <prelude.sail>
$[test]
val main : unit -> unit

function main() -> unit = {
  $[some_attribute "with args"]
  print_int(42)
}

// EXPECT:
// 42
