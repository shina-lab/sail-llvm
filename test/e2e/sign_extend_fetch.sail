// Bug: typevar 'n from outer function leaks into inner function
// that also uses 'n, causing wrong width.
//
// fetch: forall 'n. int('n) -> bits(8 * 'n)  — 'n is byte count
// read_mem: forall 'n. (implicit('n), int) -> bits('n)  — 'n is bit count
//
// When fetch(1) calls read_mem(addr), the implicit 'n should be
// 8*1 = 8. But if the outer 'n=1 binding leaks, read_mem returns
// bits(1) instead of bits(8).

default Order dec

$include <prelude.sail>
register MEM : vector(256, bits(8))
register POS : int

union exception = { Fault : int }

val read_mem : forall 'n, 'n > 0. (implicit('n), int) -> bits('n)
function read_mem(n, addr) = {
  if false then throw(Fault(0));
  match n {
    8  => MEM[addr],
    16 => MEM[addr + 1] @ MEM[addr],
    _  => zeros()
  }
}

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  if false then throw(Fault(0));
  let p = POS;
  let r : bits(8 * 'n) = read_mem(p);
  POS = p + n;
  r
}

val main : unit -> unit

function main() -> unit = {
  MEM[0] = 0x6A;
  POS = 0;

  try {
    let v : bits(8) = fetch(1);
    print_bits(v);
  } catch {
    Fault(_) => ()
  }
}

// EXPECT:
// 0x6A
