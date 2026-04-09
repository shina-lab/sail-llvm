default Order dec

function add(a : int, b : int) -> int = a + b

function main() -> unit = {
  // `add` takes two ints; passing three is an unambiguous arity bug.
  // The check uses the source-level FunDef rather than the lowered Fn
  // type, so it doesn't trip on struct params (which lower to Tuple)
  // or implicit('n) params (which can be passed or omitted).
  print_int(add(1, 2, 3))
}

// EXPECT-ERROR:
// sema_call_arity.sail:10:13: error: function 'add' expects 2 argument(s), got 3
