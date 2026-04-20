// Overload resolution for a function whose single parameter is a
// struct type used to pick the wrong alternative. `fn_param_span`
// unconditionally unwrapped a single-Tuple Fn param into its
// elements — but a struct parameter lowers to exactly that shape
// (Tuple with struct_name_id set), so a `function f(s : MyStruct)
// -> string` with MyStruct carrying N fields looked like an N-arg
// function to the overload resolver. The first param then
// appeared as the struct's first field's type, matching overloads
// that take something else entirely.
//
// Guard the unwrap on an anonymous tuple (struct_name_id == 0).

default Order dec

$include <prelude.sail>

struct MyStruct = {
  a : int,
  b : bool,
  c : bits(8),
}

val show_struct : MyStruct -> string
function show_struct(s) = "s"

val show_bool : bool -> string
function show_bool(b) = if b then "T" else "F"

overload show = {show_bool, show_struct}

function test() -> unit = {
  let s : MyStruct = struct { a = 1, b = true, c = 0xAB };
  // Overload resolver must pick show_struct, not collapse MyStruct's
  // first field `a : int` into show_bool's `bool` param and mis-type
  // the call.
  print_endline(show(s));
  print_endline(show(true))
}

val main : unit -> unit

function main() = {
  test()
}

// EXPECT:
// s
// T
