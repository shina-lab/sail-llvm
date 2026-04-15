// Effect annotations on val specs and function types. Real Sail
// specs declare what effects each function may produce via
// `-> ty effect { rmem, wmem, escape }`. We don't track effects
// yet, so the parser consumes and discards the annotation.

default Order dec

$include <prelude.sail>
val read_word : int -> int effect {rmem}
function read_word(addr) = addr * 2 + 1

val write_word : (int, int) -> int effect {rmem, wmem}
function write_word(addr, value) = addr + value

val pure_helper : int -> int pure
function pure_helper(x) = x * x

val main : unit -> unit

function main() = {
  print_int(read_word(7));      // 15
  print_int(write_word(2, 3));  // 5
  print_int(pure_helper(4))     // 16
}

// EXPECT:
// 15
// 5
// 16
