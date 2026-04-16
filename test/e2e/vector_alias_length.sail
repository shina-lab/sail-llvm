default Order dec
$include <prelude.sail>

type n_regs : Int = 4
type reg_file = vector(n_regs, dec, int)

register REGS : reg_file

val main : unit -> unit
function main() = {
  REGS = [0, 0, 0, 0];
  REGS[0] = 10;
  REGS[1] = 20;
  REGS[2] = 30;
  REGS[3] = 40;
  print_int(REGS[0]);
  print_int(REGS[1]);
  print_int(REGS[2]);
  print_int(REGS[3])
}

// EXPECT:
// 10
// 20
// 30
// 40
