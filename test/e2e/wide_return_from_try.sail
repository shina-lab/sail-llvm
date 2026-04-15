// Tests that a wide (>64-bit) value returned from an extern through
// a try/catch block preserves all bits. Reproduces the LGDT bug where
// phys_read's 80-bit __read_mem return gets truncated to 64 bits in
// the exception tuple handling.

default Order dec

$include <prelude.sail>
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit

function try_load_80(addr : bits(64)) -> bits(80) = {
  try {
    mem_load(addr, 80)
  } catch {
    _ => zeros()
  }
}

val main : unit -> unit

function main() = {
  let base : bits(64) = 0xFFFFFFFF8160F000;
  let limit : bits(16) = 0x007F;
  let descriptor : bits(80) = base @ limit;

  // Store 80-bit value
  mem_store(0x1000, 80, descriptor);

  // Read back through try/catch wrapper (like phys_read does)
  let v : bits(80) = try_load_80(0x1000);
  let rb_base : bits(64) = v[79..16];
  print_int(unsigned(rb_base[15..0]));  // 0xF000 = 61440
  print_int(unsigned(rb_base[63..48]))  // 0xFFFF = 65535
}

// EXPECT:
// 61440
// 65535
