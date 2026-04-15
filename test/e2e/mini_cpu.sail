// Tiny accumulator-machine simulator: PC, accumulator, 16-word
// memory, and a small instruction set (LDI imm, ADD [addr], STO
// [addr], PRT, HLT). Runs a 6-instruction program that computes
// 5+7=12 via memory storage. Exercises the foreach-while
// dispatch loop, vector load/store of int, and step-returning-bool
// for the loop continuation.

default Order dec

$include <prelude.sail>
register pc  : int = 0
register acc : int = 0
register mem : vector(16, dec, int)

function load(addr : int) -> int = mem[addr]
function store(addr : int, vv : int) -> unit = mem[addr] = vv

function step(prog : vector(16, dec, int)) -> bool = {
  let inst = prog[pc];
  let opcode = inst / 1000;
  let arg = inst % 1000;
  let cont = match opcode {
    1 => { acc = arg; true },
    2 => { acc = acc + load(arg); true },
    3 => { store(arg, acc); true },
    4 => { print_int(acc); true },
    9 => false,
    _ => true
  };
  pc = pc + 1;
  cont
}

function run(prog : vector(16, dec, int)) -> unit = {
  pc = 0;
  var cont : bool = true;
  while cont do { cont = step(prog) }
}

val main : unit -> unit

function main() = {
  // Program: LDI 5; STO 0; LDI 7; ADD [0]; PRT; HLT.
  let prog : vector(16, dec, int) = [
    1005, 3000, 1007, 2000, 4000, 9000,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0
  ];
  run(prog)
}

// EXPECT:
// 12
