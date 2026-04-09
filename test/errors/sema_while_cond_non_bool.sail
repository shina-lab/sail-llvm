default Order dec

function f(n : int) -> int = {
  let r = 0;
  // `while n` — n is an int, not a bool. The user almost certainly
  // meant `while n > 0`. Without this check the loop would silently
  // coerce the int and run as long as the value is non-zero.
  while n do {
    r = r + 1
  };
  r
}

function main() -> unit = print_int(f(3))

// EXPECT-ERROR:
// sema_while_cond_non_bool.sail:8:9: error: loop condition must be boolean
