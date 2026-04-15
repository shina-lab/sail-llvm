// A helper function throws; main catches via a wildcard try.
// Exercises the explicit-error-return rewrite end-to-end:
//   - `bad` is may-throw, so its return type becomes {i64, i64}.
//   - `main` is NOT may-throw (the throw escapes through a wildcard
//     catch) and keeps its plain Unit return.
//   - The call to `bad` inside `main`'s try body extracts the status
//     field and branches to the catch handler on a non-zero status.

default Order dec

$include <prelude.sail>
function bad() -> int = {
  print_endline("calling bad");
  throw 7
}

val main : unit -> unit

function main() = {
  print_endline("before");
  try {
    let _ = bad() in
    print_endline("unreachable")
  } catch {
    _ => print_endline("caught")
  };
  print_endline("after")
}

// EXPECT:
// before
// calling bad
// caught
// after
