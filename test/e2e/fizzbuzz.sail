// FizzBuzz from 1 to 15. Tests nested if and division.

default Order dec

$include <prelude.sail>
function fizzbuzz_one(n : int) -> int = {
  if n % 15 == 0 then -3       // -3 = FizzBuzz
  else if n % 3 == 0 then -1   // -1 = Fizz
  else if n % 5 == 0 then -2   // -2 = Buzz
  else n
}

val main : unit -> unit

function main() = {
  var i : int = 1;
  while i <= 15 do {
    print_int(fizzbuzz_one(i));
    i = i + 1
  }
}

// EXPECT:
// 1
// 2
// -1
// 4
// -2
// -1
// 7
// 8
// -1
// -2
// 11
// -1
// 13
// 14
// -3
