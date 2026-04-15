// is_prime via trial division. Three early-return guards then
// a while loop with two-step increment. Different from the
// existing sieve test in that it uses trial division per query
// instead of marking a sieve up-front.

default Order dec

$include <prelude.sail>
function is_prime(n : int) -> bool = {
  if n < 2 then return false;
  if n == 2 then return true;
  if n % 2 == 0 then return false;
  var i : int = 3;
  while i * i <= n do {
    if n % i == 0 then return false;
    i = i + 2
  };
  true
}

val main : unit -> unit

function main() = {
  foreach (n from 0 to 20) {
    if is_prime(n) then print_int(n)
  }
}

// EXPECT:
// 2
// 3
// 5
// 7
// 11
// 13
// 17
// 19
