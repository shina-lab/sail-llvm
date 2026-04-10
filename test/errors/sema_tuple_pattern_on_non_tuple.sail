default Order dec

function f(n : int) -> int =
  match n {
    // The scrutinee is an int, not a tuple. The pattern can never
    // match — unambiguous typo. Without this check the bindings of
    // a / b silently became Unknown and the IR builder either
    // crashed or produced nonsense.
    (a, b) => a + b,
    _      => 0
  }

function main() -> unit = {
  print_int(f(0));
  let y : int = "force error";
}

// EXPECT-ERROR:
// sema_tuple_pattern_on_non_tuple.sail:9:5: warning: tuple pattern used on a non-tuple value
// error: let annotation says int but value has type string
