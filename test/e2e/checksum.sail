// Simple checksum that exercises arithmetic, conditionals, and recursion.

default Order dec

$include <prelude.sail>
function fold_carry(x : int) -> int =
  if x > 65535 then (x & 65535) + (x / 65536)
  else x

function fold_to_16(x : int) -> int = {
  let s1 = fold_carry(x);
  let s2 = fold_carry(s1);
  s2
}

function checksum4(a : int, b : int, c : int, d : int) -> int = {
  let sum = a + b + c + d;
  let folded = fold_to_16(sum);
  (65535 - folded) & 65535
}

val main : unit -> unit

function main() = {
  print_int(checksum4(17664, 52, 0, 0));
  print_int(checksum4(17664, 52, 4660, 22136));
  print_int(checksum4(65535, 65535, 65535, 65535))
}

// EXPECT:
// 47819
// 21023
// 0
