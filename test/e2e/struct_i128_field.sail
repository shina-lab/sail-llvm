// Test: may-throw load_seg reads GDT, parses descriptor, stores in
// vector. Then get_cs_db reads back the seg_db field.
// Both load_seg and read_phys can throw.

default Order dec

struct SegDesc = {
  seg_base    : bits(64),
  seg_limit   : bits(32),
  seg_type    : bits(4),
  seg_s       : bits(1),
  seg_dpl     : int,
  seg_present : bits(1),
  seg_db      : bits(1),
  seg_l       : bits(1),
  seg_g       : bits(1),
}

register Cache : vector(6, SegDesc)
register SegReg : vector(6, bits(16))

union exception = {
  Fault : int
}

function read_phys(addr : bits(64)) -> bits(32) = {
  // Simulate: throw on invalid address
  if unsigned(addr) > 1000 then throw(Fault(0));
  match unsigned(addr) {
    8  => 0x0000FFFF,
    12 => 0x00CF9A00,
    16 => 0x00000000,
    20 => 0x00209800,
    _  => 0x00000000
  }
}

function parse_descriptor(lo : bits(32), hi : bits(32)) -> SegDesc =
  struct {
    seg_base    = zero_extend(hi[31..24] @ hi[7..0] @ lo[31..16]),
    seg_limit   = if hi[23] == 0b1 then zero_extend(hi[19..16] @ lo[15..0]) @ 0xFFF
                  else zero_extend(hi[19..16] @ lo[15..0]),
    seg_type    = hi[11..8],
    seg_s       = hi[12],
    seg_dpl     = unsigned(hi[14..13]),
    seg_present = hi[15],
    seg_db      = hi[22],
    seg_l       = hi[21],
    seg_g       = hi[23],
  }

function load_segment_register(idx : int, selector : bits(16)) -> unit = {
  // Write selector
  SegReg[idx] = selector;
  // Read GDT entry
  let offset = unsigned(selector[15..3]) * 8;
  let addr : bits(64) = to_bits(64, offset);
  let lo = read_phys(addr);
  let hi = read_phys(addr + 4);
  // Parse and store descriptor
  Cache[idx] = parse_descriptor(lo, hi);
}

function get_cs_db() -> bits(1) = Cache[1].seg_db

function opsize(has_prefix : bool) -> {16, 32, 64} =
  if get_cs_db() == 0b1 then {
    if has_prefix then 16 else 32
  } else {
    if has_prefix then 32 else 16
  }

function main() -> unit = {
  try {
    // Load 32-bit CS
    load_segment_register(1, 0x0008);
    print_endline(dec_str(opsize(false)));

    // Load 64-bit CS
    load_segment_register(1, 0x0010);
    print_endline(dec_str(opsize(false)));
  } catch {
    Fault(_) => print_endline("fault")
  }
}

// EXPECT:
// 32
// 16
