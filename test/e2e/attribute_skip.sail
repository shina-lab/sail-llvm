// Test $[...] attribute annotations are silently skipped.

default Order dec

$[test]
function main() -> unit = {
  $[some_attribute "with args"]
  print_int(42)
}

// EXPECT:
// 42
