default Order dec

union Pair = { Mk : (int, int) }

function get_first(p : Pair) -> int =
  match p {
    // `Mk` takes two ints; passing three is an unambiguous arity bug.
    // Surface forms `Mk(a, b)` and `Mk((a, b))` are both accepted by
    // the check; this one matches neither.
    Mk(a, b, c) => a + b + c
  }

function main() -> unit = {
  print_int(get_first(Mk(1, 2)));
  let y : int = "force error";
}

// EXPECT-ERROR:
// sema_constructor_arity.sail:10:5: warning: constructor 'Mk' expects 2 argument(s), got 3
// error: let annotation says int but value has type string
