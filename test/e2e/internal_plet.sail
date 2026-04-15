// Sail's `internal_plet pat = e in body` expression form. Emitted
// by the upstream Sail compiler in lowered output and used in some
// hand-written specs. Semantically identical to `let ... in` for
// our purposes — both desugar to ExprKind::Let.

default Order dec

$include <prelude.sail>
function dbl(x : int) -> int =
  internal_plet y = x + x in y

function quad(x : int) -> int =
  internal_plet a = x + x in
  internal_plet b = a + a in
  b

val main : unit -> unit

function main() = {
  print_int(dbl(7));    // 14
  print_int(quad(3));   // 12
  print_int(dbl(0));    // 0
  print_int(quad(10))   // 40
}

// EXPECT:
// 14
// 12
// 0
// 40
