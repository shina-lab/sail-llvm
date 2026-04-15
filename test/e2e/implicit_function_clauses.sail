// Regression: real Sail allows the implicit-clause form
//   function f(0) = body0
//   function f(n) = bodyN
// — multiple definitions of the same function whose parameters use
// literal / constructor patterns are merged into a single match-
// dispatched body, exactly like `function clause f(pat) = body`.
// The parser only entered pattern-parsing mode for the explicit
// `function clause` keyword, so the literal-pattern definitions
// silently became wildcard-parameter functions whose bodies were
// dropped by the merge pass; only the last (Var-pattern) clause
// survived, and it was attached as a wildcard arm whose body's
// reference to the original parameter name resolved to const-0.
//
// Two-part fix:
//   parser: when the first parameter token is a literal, switch
//   the whole parameter list into clause-pattern parsing mode so
//   the literal patterns survive into sema.
//   sema:   in the merge pass, when a non-clause FunDef is
//   absorbed as the fallback arm, build the arm's pattern from
//   the original parameter names (Var or Tuple-of-Vars) instead
//   of a Wildcard, so the body's references resolve.

default Order dec

$include <prelude.sail>
val classify_int : int -> int
function classify_int(0)  = 100
function classify_int(1)  = 200
function classify_int(n)  = n * 10

val classify_str : int -> string
function classify_str(0) = "zero"
function classify_str(1) = "one"
function classify_str(n) = "many"

// Constructor patterns in implicit-clause position must also work.
union shape = { Circle : int, Square : int, Empty : unit }

val area : shape -> int
function area(Circle(r)) = r * r * 3
function area(Square(s)) = s * s
function area(Empty())   = 0

// Mixed wildcard / literal / Var across multiple parameters: each
// definition must be promoted to a clause if any of its parameters
// is non-Var, not just the first.
val cmp : (int, int) -> int
function cmp(0, 0) = 0
function cmp(0, _) = -1
function cmp(_, 0) = 1
function cmp(a, b) = if a < b then -1 else if a > b then 1 else 0

// `function f(n) if guard = body` without the explicit `clause`
// keyword. The presence of an `if` after the parameter list also
// promotes to a clause.
val sgn : int -> int
function sgn(0)             = 0
function sgn(n) if n < 0    = -1
function sgn(n)             = 1

val main : unit -> unit

function main() = {
  print_int(classify_int(0));                    // 100
  print_int(classify_int(1));                    // 200
  print_int(classify_int(7));                    // 70
  print_int(string_length(classify_str(0)));     // 4
  print_int(string_length(classify_str(1)));     // 3
  print_int(string_length(classify_str(99)));    // 4
  print_int(area(Circle(5)));                    // 75
  print_int(area(Square(4)));                    // 16
  print_int(area(Empty()));                      // 0
  print_int(cmp(0, 0));                          // 0
  print_int(cmp(0, 5));                          // -1
  print_int(cmp(5, 0));                          // 1
  print_int(cmp(3, 7));                          // -1
  print_int(cmp(7, 3));                          // 1
  print_int(cmp(4, 4));                          // 0
  print_int(sgn(0));                             // 0
  print_int(sgn(-5));                            // -1
  print_int(sgn(5))                              // 1
}

// EXPECT:
// 100
// 200
// 70
// 4
// 3
// 4
// 75
// 16
// 0
// 0
// -1
// 1
// -1
// 1
// 0
// 0
// -1
// 1
