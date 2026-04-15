// Pattern guards on `function clause` declarations. The `if guard`
// between the parameter list and the body becomes the synthetic
// match arm's guard, so the same value can match multiple clauses
// and the first one whose guard succeeds wins.

default Order dec

$include <prelude.sail>
val sign : int -> int
function clause sign(x) if x > 0 = 1
function clause sign(x) if x < 0 = -1
function clause sign(_)          = 0

val classify : int -> int
function clause classify(n) if n < 0       = -1   // negative
function clause classify(0)                = 0    // exactly zero
function clause classify(n) if n < 10      = 1    // small positive
function clause classify(n) if n < 100     = 2    // medium positive
function clause classify(_)                = 3    // large

val abs2 : (int, int) -> int
function clause abs2(a, b) if a + b >= 0 = a + b
function clause abs2(a, b)               = 0 - (a + b)

val main : unit -> unit

function main() = {
  print_int(sign(7));        // 1
  print_int(sign(-3));       // -1
  print_int(sign(0));        // 0

  print_int(classify(-5));   // -1
  print_int(classify(0));    // 0
  print_int(classify(5));    // 1
  print_int(classify(50));   // 2
  print_int(classify(500));  // 3

  print_int(abs2(3, 4));     // 7
  print_int(abs2(-3, -4))    // 7
}

// EXPECT:
// 1
// -1
// 0
// -1
// 0
// 1
// 2
// 3
// 7
// 7
