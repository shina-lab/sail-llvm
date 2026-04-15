// Sail prelude `string_length` builtin. The runtime provides a
// bare-named `string_length` function so the SIR Call lowering's
// fall-through path resolves it at link time. The sema layer
// declares it with a precise (string -> int) type so call sites
// pick the right return type instead of collapsing to Unit.

default Order dec

$include <prelude.sail>
function describe(s : string) -> int = string_length(s)

val main : unit -> unit

function main() = {
  print_int(describe(""));            // 0
  print_int(describe("a"));           // 1
  print_int(describe("hello"));       // 5
  print_int(describe("hello world"))  // 11
}

// EXPECT:
// 0
// 1
// 5
// 11
