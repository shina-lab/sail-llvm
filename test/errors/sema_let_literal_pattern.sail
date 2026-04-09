default Order dec

function compute() -> int = 42

function main() -> unit = {
  // `let 5 = compute()` is a refutable pattern in an irrefutable
  // position — only succeeds when compute() happens to return 5
  // at runtime, and binds nothing useful either way. Always a typo.
  let 5 = compute();
  print_int(0)
}

// EXPECT-ERROR:
// sema_let_literal_pattern.sail:9:7: error: let pattern is a literal — use a name or wildcard
