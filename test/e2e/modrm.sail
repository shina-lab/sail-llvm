// Mini x86 ModR/M decoder built from a 3-field bitfield. Validates
// that bitfield field reads return the right slice widths and that
// `unsigned()` lifts a bits('n) into an integer for arithmetic.

default Order dec

$include <prelude.sail>
bitfield ModRM : bits(8) = {
  mod : 7 .. 6,
  reg : 5 .. 3,
  rm  : 2 .. 0
}

function describe(b : bits(8)) -> int = {
  let mr = Mk_ModRM(b);
  let m : int = unsigned(mr.mod);
  let r : int = unsigned(mr.reg);
  let rm : int = unsigned(mr.rm);
  m * 100 + r * 10 + rm
}

val main : unit -> unit

function main() = {
  // 0xc0 = 11 000 000 = mod=3, reg=0, rm=0
  print_int(describe(0xc0));
  // 0x4f = 01 001 111 = mod=1, reg=1, rm=7
  print_int(describe(0x4f));
  // 0x9d = 10 011 101 = mod=2, reg=3, rm=5
  print_int(describe(0x9d))
}

// EXPECT:
// 300
// 117
// 235
