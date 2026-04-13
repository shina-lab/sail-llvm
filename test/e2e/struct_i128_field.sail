// Test: read seg_db from Cache[CS] and use it to determine opsize.
// This is the exact pattern from the x86 model's opsize function.

default Order dec

struct Entry = {
  base  : bits(64),
  limit : bits(32),
  typ   : bits(4),
  s     : bits(1),
  dpl   : int,
  present : bits(1),
  db    : bits(1),
  l     : bits(1),
  g     : bits(1),
}

register Cache : vector(6, Entry)

// Mimic CS = segment index 1, SS = segment index 2
function get_cs_db() -> bits(1) = Cache[1].db

struct Prefixes = {
  has_opsize : bool
}

val opsize : Prefixes -> {16, 32, 64}
function opsize(pfx) =
  if get_cs_db() == 0b1 then {
    if pfx.has_opsize then 16 else 32
  } else {
    if pfx.has_opsize then 32 else 16
  }

function main() -> unit = {
  // Set CS cache entry (index 1) with db=1
  Cache[1] = struct {
    base = 0x0000000000000000,
    limit = 0x000FFFFF,
    typ = 0xA,
    s = 0b1,
    dpl = 0,
    present = 0b1,
    db = 0b1,
    l = 0b0,
    g = 0b1
  };
  let pfx = struct { has_opsize = false };
  let os = opsize(pfx);
  print_int(os);
}

// EXPECT:
// 32
