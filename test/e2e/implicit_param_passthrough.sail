// Tests that implicit parameters are correctly threaded through
// function calls. The inner function's implicit width should match
// what the outer function passes, not a hardcoded default.

default Order dec

val inner : forall 'n, 8 <= 'n & 'n <= 64. (implicit('n), int) -> int
function inner(n, x) = {
  // n should be the width parameter, x is data
  n + x
}

val outer : forall 'w, 'w in {16, 32, 64}. int('w) -> int
function outer(w) = {
  inner(w, 100)
}

function main() = {
  print_int(outer(16));
  print_int(outer(32));
  print_int(outer(64))
}

// EXPECT:
// 116
// 132
// 164
