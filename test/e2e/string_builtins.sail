// Sail prelude string builtins beyond string_length: startswith,
// drop, take, of_bool, of_int. The runtime provides bare-named
// implementations and sema knows their (string|int|bool) -> ...
// signatures so call sites pick the right return type.

default Order dec

$include <prelude.sail>
val main : unit -> unit

function main() = {
  // string_startswith
  print_int(if string_startswith("hello world", "hello") then 1 else 0); // 1
  print_int(if string_startswith("nope",        "hello") then 1 else 0); // 0
  print_int(if string_startswith("hi",          "hello") then 1 else 0); // 0

  // string_take / string_drop
  print_endline(string_take("hello world", 5));    // "hello"
  print_endline(string_drop("hello world", 6));    // "world"
  print_endline(string_take("abc", 99));           // "abc" (clamped)
  print_endline(string_drop("abc", 99));           // ""    (clamped)

  // string_of_bool / string_of_int
  print_endline(string_of_bool(true));             // "true"
  print_endline(string_of_bool(false));            // "false"
  print_endline(string_of_int(42));                // "42"
  print_endline(string_of_int(0 - 7))              // "-7"
}

// EXPECT:
// 1
// 0
// 0
// hello
// world
// abc
//
// true
// false
// 42
// -7
