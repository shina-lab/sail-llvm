// Tests that extern functions with polymorphic parameters work correctly
// when called from inside a Sail function (not directly from main).
// This exercises the pattern used in real models like sail-x86:
// - A polymorphic extern like __write_mem is declared
// - Sail wrapper functions (phys_write) call the extern
// - The wrappers get specialized at multiple widths
// - The extern is also called directly from other functions

default Order dec

$include <prelude.sail>
type qword = bits(64)

// Extern: polymorphic memory write (addr, width, data) -> unit
val mem_store : forall 'n, 'n > 0. (qword, int('n), bits('n)) -> unit

// Extern: polymorphic memory read (addr, width) -> bits('n)
val mem_load : forall 'n, 'n > 0. (qword, int('n)) -> bits('n)

// Polymorphic Sail wrapper (like sail-x86's phys_write)
function phys_write forall 'n, 'n > 0. (addr : qword, n : int('n), data : bits('n)) -> unit = {
  mem_store(addr, n, data)
}

function phys_read forall 'n, 'n > 0. (addr : qword, n : int('n)) -> bits('n) = {
  mem_load(addr, n)
}

// Higher-level wrappers that specialize phys_write/phys_read at fixed widths
function write_qword(addr : qword, data : bits(64)) -> unit =
  phys_write(addr, 64, data)

function write_word(addr : qword, data : bits(16)) -> unit =
  phys_write(addr, 16, data)

function read_qword(addr : qword) -> bits(64) =
  phys_read(addr, 64)

function read_word(addr : qword) -> bits(16) =
  phys_read(addr, 16)

// Direct call to the extern (not through a wrapper)
function direct_store(addr : qword, data : bits(32)) -> unit =
  mem_store(addr, 32, data)

function direct_load(addr : qword) -> bits(32) =
  mem_load(addr, 32)

val main : unit -> unit

function main() = {
  // 64-bit through wrapper
  write_qword(0x1000, 0x00000000DEADBEEF);
  let v64 : bits(64) = read_qword(0x1000);
  print_int(unsigned(v64));

  // 16-bit through wrapper
  write_word(0x2000, 0xBEEF);
  let v16 : bits(16) = read_word(0x2000);
  print_int(unsigned(v16));

  // 32-bit direct call
  direct_store(0x3000, 0xCAFEBABE);
  let v32 : bits(32) = direct_load(0x3000);
  print_int(unsigned(v32))
}

// EXPECT:
// 3735928559
// 48879
// 3405691582
