// Test case-split on Set-typed let binding with polymorphic pop
// through a may-throw dispatch chain.

default Order dec

register MEM : vector(256, bits(8))
register SP : bits(64)
register CS_REG : bits(16)
register SEG_DB : bits(1)
register CUR_MODE : int

union exception = {
  Fault : int
}

struct Prefixes = {
  rex_w : bool,
  has_opsize : bool,
}

val opsize : Prefixes -> {16, 32, 64}
function opsize(pfx) =
  if SEG_DB == 0b1 then {
    if pfx.has_opsize then 16 else 32
  } else {
    if pfx.has_opsize then 32 else 16
  }

val pop : forall 'n, 'n in {16, 32, 64}. (implicit('n), unit) -> bits('n)
function pop(n, _) = {
  if false then throw(Fault(0));
  let sp = SP;
  let x : bits('n) = match n {
    16 => MEM[unsigned(sp) + 1] @ MEM[unsigned(sp)],
    32 => MEM[unsigned(sp) + 3] @ MEM[unsigned(sp) + 2] @
          MEM[unsigned(sp) + 1] @ MEM[unsigned(sp)],
    _  => zeros()
  };
  SP = sp + to_bits(64, n / 8);
  x
}

val pop_far_pointer : forall 'os, 'os in {16, 32, 64}. int('os) -> (bits(64), bits(16))
function pop_far_pointer(os) = {
  let offset : bits('os) = pop(());
  let selector : bits('os) = pop(());
  (zero_extend(offset), selector[15..0])
}

function exec_retf(pfx : Prefixes) -> unit = {
  let os : {16, 32, 64} = if CUR_MODE == 3 then {
    if pfx.rex_w then 64
    else if pfx.has_opsize then 16
    else 32
  } else {
    opsize(pfx)
  };
  let (new_rip, new_cs) = pop_far_pointer(os);
  CS_REG = new_cs;
}

function dispatch(pfx : Prefixes, opcode : int) -> unit = {
  match opcode {
    203 => exec_retf(pfx),
    _   => if false then throw(Fault(0)) else ()
  }
}

function main() -> unit = {
  MEM[0] = 0x00; MEM[1] = 0x02; MEM[2] = 0x10; MEM[3] = 0x00;
  MEM[4] = 0x10; MEM[5] = 0x00; MEM[6] = 0x00; MEM[7] = 0x00;
  SP = 0x0000000000000000;
  SEG_DB = 0b1;
  CUR_MODE = 2;
  let pfx = struct { rex_w = false, has_opsize = false };
  try { dispatch(pfx, 203) }
  catch { Fault(_) => () };
  print_bits(CS_REG);
}

// EXPECT:
// 0x0010
