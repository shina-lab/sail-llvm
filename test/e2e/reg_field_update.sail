// In-place struct field update on a register and on a mutable local.
// `state.pc = 4` was previously dropped silently because the Assign
// lowering only handled bare-Var LHS.

default Order dec

$include <prelude.sail>
struct CPU = { pc : int, sp : int }
register state : CPU

val main : unit -> unit

function main() = {
  state = struct { pc = 0, sp = 100 };
  print_int(state.pc);
  print_int(state.sp);
  state.pc = 4;
  state.sp = state.sp + 8;
  print_int(state.pc);
  print_int(state.sp);
  var local : CPU = struct { pc = 1, sp = 2 };
  local.pc = 99;
  print_int(local.pc);
  print_int(local.sp)
}

// EXPECT:
// 0
// 100
// 4
// 108
// 99
// 2
