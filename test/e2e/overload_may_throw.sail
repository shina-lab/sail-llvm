// Tests that may-throw analysis works through overloaded function
// calls. When an overloaded function's alternative can throw, any
// caller of the overload must also be marked may-throw so that
// the exception can propagate correctly.

default Order dec

$include <prelude.sail>
union exception = {
  MyError : int,
}

val do_thing_a : int -> int
function do_thing_a(x) = {
  if x < 0 then throw MyError(x);
  x * 2
}

val do_thing_b : int -> int
function do_thing_b(x) = x + 1

overload do_thing = {do_thing_a, do_thing_b}

val caller : int -> int
function caller(x) = {
  // Calls through the overload — do_thing_a can throw
  do_thing(x)
}

val main : unit -> unit

function main() = {
  // Normal path
  print_int(caller(5));

  // Exception path
  let r = try { caller(-3) } catch { MyError(v) => v * 10 };
  print_int(r)
}

// EXPECT:
// 10
// -30
