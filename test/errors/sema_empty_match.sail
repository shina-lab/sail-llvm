default Order dec

// `match x { }` is a non-exhaustive match that can never produce
// a value. The IR builder used to lower it to a switch with no
// cases that traps at runtime; the user got a runtime crash with
// no source location.
function trap(x : int) -> int =
  match x { }

function main() -> unit = print_int(trap(0))

// EXPECT-ERROR:
// sema_empty_match.sail:8:3: error: match expression has no arms
