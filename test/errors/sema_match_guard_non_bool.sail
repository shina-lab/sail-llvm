default Order dec

function f(n : int) -> int =
  match n {
    // Match arm guards must be booleans. `n` here is an int — the
    // user almost certainly forgot a `> 0` comparison.
    x if n => 1,
    _      => 0
  }

function main() -> unit = print_int(f(0))

// EXPECT-ERROR:
// sema_match_guard_non_bool.sail:7:10: error: match arm guard must be boolean
