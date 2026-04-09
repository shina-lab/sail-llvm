default Order dec

// Vector literal with mismatched element types.
function main() -> unit = {
  let v = [1, "hello", 3];
  ()
}

// EXPECT-ERROR:
// error: vector element has type string, expected int
