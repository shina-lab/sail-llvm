default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  // let-in without inner type annotations
  let a : int = let b = 5 in b * 2;
  print_int(a);

  // Nested
  let r : int = let x = 10 in let y = x + 5 in x * y;
  print_int(r);

  // let-in with tuple pattern (type-less inner)
  let t : int = let (p, q) = (3, 4) in p * q;
  print_int(t);

  // Shadow
  var outer : int = 999;
  let shadow_r : int = let outer = 1 in outer + 1;
  print_int(shadow_r);
  print_int(outer)
}

// EXPECT:
// 10
// 150
// 12
// 2
// 999
