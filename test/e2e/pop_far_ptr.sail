// Bug: inside a case-split branch where 'os=32, the type annotation
// bits('os) resolves to bits(64) instead of bits(32), causing pop's
// implicit 'n to resolve to 64.

default Order dec

$include <prelude.sail>
register V : bits(32)

val get_val : forall 'n, 'n in {16, 32}. (implicit('n), unit) -> bits('n)
function get_val(n, _) = match n {
  16 => V[15..0],
  _  => V
}

function test(os : {16, 32}) -> unit = {
  let x : bits('os) = get_val(());
  print_bits(x);
}

val main : unit -> unit

function main() -> unit = {
  V = 0xDEADBEEF;
  test(32);
}

// EXPECT:
// 0xDEADBEEF
