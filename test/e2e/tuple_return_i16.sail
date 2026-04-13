// Test that a may-throw function returning (int, bits(16)) correctly
// preserves the bits(16) field through the exception tag wrapper.

default Order dec

register MEM : vector(16, bits(8))

union exception = {
  Fault : int
}

function read16(addr : int) -> bits(16) =
  MEM[addr + 1] @ MEM[addr]

function pop_val(os : int) -> bits(64) = {
  if os > 100 then throw(Fault(0));
  match os {
    16 => zero_extend(read16(0)),
    32 => zero_extend(MEM[3] @ MEM[2] @ MEM[1] @ MEM[0] : bits(32)),
    _  => zeros()
  }
}

function pop_pair(os : {16, 32}) -> (int, bits(16)) = {
  let offset = pop_val(os);
  let selector = pop_val(os);
  (unsigned(offset), selector[15..0])
}

function main() -> unit = {
  MEM[0] = 0x00;
  MEM[1] = 0x02;
  MEM[2] = 0x10;
  MEM[3] = 0x00;
  MEM[4] = 0x10;
  MEM[5] = 0x00;
  MEM[6] = 0x00;
  MEM[7] = 0x00;
  try {
    let (offset, selector) = pop_pair(32);
    print_bits(selector);
  } catch {
    Fault(_) => print_endline("fault")
  }
}

// EXPECT:
// 0x0010
