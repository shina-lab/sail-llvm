// Register declared with a struct type and an inline initializer.
// Verifies that sail_register_init correctly evaluates the StructLit
// and stores it through the register's struct'd Tuple type.

default Order dec

$include <prelude.sail>
struct CPU = { acc : int, pc : int, flags : bits(8) }
register cpu : CPU = struct { acc = 100, pc = 0x1000, flags = 0xff }

val main : unit -> unit

function main() = {
  print_int(cpu.acc);
  print_int(cpu.pc);
  print_bits(cpu.flags);
  cpu.acc = 200;
  print_int(cpu.acc)
}

// EXPECT:
// 100
// 4096
// 0xFF
// 200
