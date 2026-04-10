default Order dec

union IntOrStr = {
  AnInt : int,
  AStr : string
}

// Match over a union that omits a variant.
function main() -> unit = {
  let v : IntOrStr = AnInt(42);
  let x = match v {
    AnInt(n) => print_int(n)
  };
  // Force an error so the test framework sees failure.
  let y : int = "not an int";
  ()
}

// EXPECT-ERROR:
// warning: non-exhaustive match; missing: AStr
// error: let annotation says int but value has type string
