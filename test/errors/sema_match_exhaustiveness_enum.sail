default Order dec

enum Color = Red | Green | Blue

// Match over an enum that omits a variant.
function main() -> unit = {
  let c : Color = Red;
  let x = match c {
    Red => 1,
    Green => 2
  };
  // Force an error so the test framework sees failure.
  let y : int = "not an int";
  ()
}

// EXPECT-ERROR:
// warning: non-exhaustive match; missing: Blue
// error: let annotation says int but value has type string
