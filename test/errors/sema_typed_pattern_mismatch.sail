default Order dec

function main() -> unit = {
  // `let x : int = "foo"` — the annotation says int but the value
  // is a string literal. Without this check the binding silently
  // produced an int-typed `x` whose runtime value was nonsense.
  let x : int = "foo";
  print_int(x)
}

// EXPECT-ERROR:
// sema_typed_pattern_mismatch.sail:7:17: error: let annotation says int but value has type string
