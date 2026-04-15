// Bug from sail-x86's translate_addr: a may_throw function whose
// body is `if cond then plain_value else throwing_call(...)` had
// the if-expression's result type widened to the wrapped 3-tuple
// `{T, payload, status}` returned by the throwing call. coerce()
// then dropped that tuple to zero when wrapping the success
// return, so every translate_addr call resolved to address 0 and
// the smoke fetch saw all-zero memory.
//
// Fix: when the body's inferred result type is a Tuple but the
// declared user return type is a scalar, extract element 0 (the
// success value) before coercing.

default Order dec

$include <prelude.sail>
union exn = { Bad : int }

val maybe_throw : int -> int
function maybe_throw(x) = {
  if x < 0 then throw(Bad(x));
  x * 2
}

val translate : (bool, int) -> int
function translate(use_throw, x) = {
  if use_throw then maybe_throw(x)
  else x + 100
}

val main : unit -> unit

function main() = {
  print_int(translate(false, 5));   // 5 + 100 = 105
  print_int(translate(true, 7));    // maybe_throw(7) = 14
  print_int(translate(false, 0));   // 0 + 100 = 100
  print_int(translate(true, 9))     // maybe_throw(9) = 18
}

// EXPECT:
// 105
// 14
// 100
// 18
