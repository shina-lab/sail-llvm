// None must take its layout from the other branch, or from the inner
// type parameter when it is itself the argument to Some.
default Order dec
$include <prelude.sail>

type pair = (int, int)

function get(x : option(pair)) -> int = match x {
  Some((a, b)) => a + b,
  None() => -100
}

function wrap(n : int) -> option(pair) =
  if n < 0 then None() else Some((n, 1))

function unwrap(x : option(option(pair))) -> int = match x {
  Some(v) => get(v),
  None() => -200
}

function choose(b : bool) -> int = {
  let x = if b then None() else wrap(81);
  get(x)
}

val main : unit -> unit
function main() = {
  print_int(choose(false));
  print_int(choose(true));
  print_int(unwrap(Some(wrap(9))));
  print_int(unwrap(Some(None())));
  print_int(unwrap(None()))
}

// EXPECT:
// 82
// -100
// 10
// -100
// -200
