// Sieve of Eratosthenes for primes < 20. Combines a register-typed
// vector, foreach init, nested while-with-mutable-counter, and
// vector index updates inside a conditional.

default Order dec

$include <prelude.sail>
register sieve : vector(20, dec, int)

val main : unit -> unit

function main() = {
  foreach (i from 0 to 19) sieve[i] = 1;
  sieve[0] = 0;
  sieve[1] = 0;
  foreach (i from 2 to 19) {
    if sieve[i] == 1 then {
      var j : int = i * 2;
      while j < 20 do {
        sieve[j] = 0;
        j = j + i
      }
    }
  };
  foreach (i from 2 to 19) {
    if sieve[i] == 1 then print_int(i)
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
