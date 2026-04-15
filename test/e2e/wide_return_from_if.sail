// Tests that a wide (>64-bit) value returned from an extern through
// an if/else block preserves all bits. Reproduces the phys_read
// pattern where __read_mem returns bits(80) inside an if/else
// (EPT active check), and the convergence variable truncates to 64.

default Order dec

$include <prelude.sail>
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit

register flag : bool

function guarded_load_80(addr : bits(64)) -> bits(80) = {
  if flag then
    mem_load(addr + 0x10000, 80)
  else
    mem_load(addr, 80)
}

val main : unit -> unit

function main() = {
  let base : bits(64) = 0xFFFFFFFF8160F000;
  let limit : bits(16) = 0x007F;
  let descriptor : bits(80) = base @ limit;

  // Store 80-bit value
  mem_store(0x1000, 80, descriptor);

  // Read through if/else (flag=false path)
  flag = false;
  let v : bits(80) = guarded_load_80(0x1000);
  let rb_base : bits(64) = v[79..16];
  print_int(unsigned(rb_base[15..0]));  // 0xF000 = 61440
  print_int(unsigned(rb_base[63..48]))  // 0xFFFF = 65535
}

// EXPECT:
// 61440
// 65535
