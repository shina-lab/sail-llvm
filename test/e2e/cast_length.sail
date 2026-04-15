// Two small features that landed together: type-ascription cast
// `(e : ty)` and the `length(bv)` builtin. Cast was previously
// falling through to the default emit_const_int(0) so any literal
// with an explicit type became zero. length wasn't a builtin at all
// so any reference resolved as an undefined external symbol.

default Order dec

$include <prelude.sail>
function w(b : bits(16)) -> int = length(b)
function w8(b : bits(8))  -> int = length(b)

val main : unit -> unit

function main() = {
  print_int(w(0xabcd : bits(16)));
  print_int(w8(0xab : bits(8)));
  // Cast int -> int (no-op).
  let x : int = (42 : int);
  print_int(x);
  // Cast bits -> int via unsigned (existing builtin).
  let y : bits(16) = 0x00ff : bits(16);
  print_int(unsigned(y))
}

// EXPECT:
// 16
// 8
// 42
// 255
