default Order dec

// if-then without else where the then-branch produces a non-unit value.
// Combined with an actual error so the compilation fails.
function main() -> unit = {
  let x : int = if true then 42;
  let y : int = "not an int";
  ()
}

// EXPECT-ERROR:
// warning: if-then without else; result is unit when false
// error: let annotation says int but value has type string
