default Order dec

function f(n : int) -> int =
  // `if n then ... else ...` — n is an int, not a bool. The user
  // almost certainly meant `if n != 0 then ...`. Without this check
  // the IR builder used to silently coerce the int to a truthy/
  // falsy test which produced surprising branch dispatch.
  if n then 1 else 0

function main() -> unit = print_int(f(5))

// EXPECT-ERROR:
// sema_if_cond_non_bool.sail:8:6: error: if condition must be boolean
