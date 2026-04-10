// Tests that a narrow memory write preserves surrounding bytes when
// int data flows through a polymorphic chain. The caller provides
// the width context through its own type variable binding.

default Order dec

val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

function write_val forall 'n, 'n > 0. (addr : bits(64), n : int('n), data : bits('n)) -> unit =
  mem_store(addr, n, data)

val push : forall 'n, 8 <= 'n & 'n <= 64. (implicit('n), bits(64), bits('n)) -> unit
function push(n, addr, data) =
  write_val(addr, n, data)

// Caller provides width context: 'n = 16 from the bits(16) parameter
function deliver16(addr : bits(64), err : bits(16)) -> unit =
  push(addr, err)

// Caller provides width context: 'n = 32 from the bits(32) parameter
function deliver32(addr : bits(64), err : bits(32)) -> unit =
  push(addr, err)

function main() = {
  // Write 64-bit value with marker 0x02 at byte 4
  mem_store(0x1000, 64, 0x0000000200000010);

  // 16-bit write — must only modify bytes 2-3
  deliver16(0x1002, 0xFFFF);

  let v : bits(64) = mem_load(0x1000, 64);
  print_int(unsigned(v[39..32]));  // byte 4 = 0x02 = 2
  print_int(unsigned(v[31..0]))    // 0xFFFF0010 = 4294901776
}

// EXPECT:
// 2
// 4294901776
