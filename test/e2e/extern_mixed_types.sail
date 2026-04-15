// Tests extern functions with mixed parameter types:
// fixed-width bitvectors (bits(N)), polymorphic bitvectors (bits('n)),
// integers, and unit returns. This exercises the common patterns
// used by Sail model externs like memory read/write.

default Order dec

$include <prelude.sail>
// Simulates a memory read: takes address + width, returns bits('n)
val mock_mem_read : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

// Simulates a memory write: takes address + width + data, returns unit
val mock_mem_write : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit

// Fixed-width extern: takes bits(16), returns bits(8)
val narrow_op : bits(16) -> bits(8)

val main : unit -> unit

function main() = {
  // Write 32 bits
  mock_mem_write(0x1000, 32, 0xDEADBEEF);
  // Read 32 bits back
  let v32 : bits(32) = mock_mem_read(0x1000, 32);
  print_int(unsigned(v32));  // 0xDEADBEEF = 3735928559

  // Write 64 bits
  mock_mem_write(0x2000, 64, 0x1234567890ABCDEF);
  // Read 64 bits back
  let v64 : bits(64) = mock_mem_read(0x2000, 64);
  print_int(unsigned(v64));

  // Fixed-width: extract low byte from 16-bit value
  let lo : bits(8) = narrow_op(0xAB42);
  print_int(unsigned(lo))  // 0x42 = 66
}

// EXPECT:
// 3735928559
// 1311768467294899695
// 66
