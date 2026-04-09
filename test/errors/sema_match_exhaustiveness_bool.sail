default Order dec

// Match over bool that only handles true.
function main() -> unit = {
  let b : bool = true;
  let x = match b {
    true => 1
  };
  // Force an error so the test framework sees failure.
  let y = unknown_name;
  ()
}

// EXPECT-ERROR:
// warning: non-exhaustive match; missing: false
// error: unknown name 'unknown_name'
