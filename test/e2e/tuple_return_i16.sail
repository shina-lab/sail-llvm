// Test that a may-throw function returning (int, bits(16)) correctly
// preserves both fields through the exception tag wrapper.

default Order dec

register MEM : vector(16, bits(8))
register POS : int

union exception = {
  Fault : int
}

function read16(addr : int) -> bits(16) =
  MEM[addr + 1] @ MEM[addr]

function read32(addr : int) -> bits(32) =
  MEM[addr + 3] @ MEM[addr + 2] @ MEM[addr + 1] @ MEM[addr]

function pop_val(os : int) -> bits(64) = {
  if os > 100 then throw(Fault(0));
  let p = POS;
  let r : bits(64) = match os {
    16 => zero_extend(read16(p)),
    32 => zero_extend(read32(p)),
    _  => zeros()
  };
  POS = p + os / 8;
  r
}

function pop_pair(os : {16, 32}) -> (int, bits(16)) = {
  let offset = pop_val(os);
  let selector = pop_val(os);
  (unsigned(offset), selector[15..0])
}

function main() -> unit = {
  // Stack layout: offset=0x00100200 (4 bytes), selector=0x00000010 (4 bytes)
  MEM[0] = 0x00;  // offset byte 0
  MEM[1] = 0x02;  // offset byte 1
  MEM[2] = 0x10;  // offset byte 2
  MEM[3] = 0x00;  // offset byte 3
  MEM[4] = 0x10;  // selector byte 0
  MEM[5] = 0x00;  // selector byte 1
  MEM[6] = 0x00;  // selector byte 2
  MEM[7] = 0x00;  // selector byte 3
  POS = 0;
  try {
    let (offset, selector) = pop_pair(32);
    print_bits(selector);
  } catch {
    Fault(_) => print_endline("fault")
  }
}

// EXPECT:
// 0x0010
