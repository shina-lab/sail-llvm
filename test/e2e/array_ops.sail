// Two register-vectors with array operations: copy a→b in
// order, then reverse-copy a→b. Locks in vector load + store
// in a foreach loop, both with index expressions involving
// arithmetic.

default Order dec

$include <prelude.sail>
register a : vector(8, dec, int)
register b : vector(8, dec, int)

function copy() -> unit = {
  foreach (i from 0 to 7) {
    b[i] = a[i]
  }
}

function reverse_into() -> unit = {
  foreach (i from 0 to 7) {
    b[7 - i] = a[i]
  }
}

val main : unit -> unit

function main() = {
  foreach (i from 0 to 7) {
    a[i] = (i + 1) * 10;
    b[i] = 0
  };
  copy();
  foreach (i from 0 to 7) print_int(b[i]);
  reverse_into();
  foreach (i from 0 to 7) print_int(b[i])
}

// EXPECT:
// 10
// 20
// 30
// 40
// 50
// 60
// 70
// 80
// 80
// 70
// 60
// 50
// 40
// 30
// 20
// 10
