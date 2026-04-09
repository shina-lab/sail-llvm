default Order dec

function add(a : int, b : int) -> int = a + b

function main() -> unit = {
  // `addd` is one edit away from `add`. The unknown-function check
  // should fire AND the Levenshtein nearest-match should suggest the
  // right name. Without this diagnostic the call silently fell
  // through to Unknown and the IR builder lowered a dead call.
  let r = addd(1, 2);
  print_int(r)
}

// EXPECT-ERROR:
// sema_unknown_function.sail:10:11: error: unknown function 'addd'
// sema_unknown_function.sail:10:11: note: did you mean 'add'?
