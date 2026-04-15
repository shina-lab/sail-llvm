// x86 condition-code dispatch. Reads the four flag bits, then
// match-dispatches on a condition code (JO/JNO/JC/JNC/JE/JNE/
// JBE/JA) returning whether the branch is taken. Mirrors the
// shape sail-x86's branch helpers use.

default Order dec

$include <prelude.sail>
bitfield Flags : bits(8) = {
  cf : 0..0, zf : 1..1, sf : 2..2, of : 3..3
}
register flags : Flags = Mk_Flags(0x00)

function cond_taken(cc : int) -> bool = {
  let cf = flags.cf == 0b1;
  let zf = flags.zf == 0b1;
  let sf = flags.sf == 0b1;
  let of_ = flags.of == 0b1;
  match cc {
    0 => of_,
    1 => not_bool(of_),
    2 => cf,
    3 => not_bool(cf),
    4 => zf,
    5 => not_bool(zf),
    6 => cf | zf,
    7 => not_bool(cf | zf),
    _ => false
  }
}

val main : unit -> unit

function main() = {
  flags.zf = 0b1;
  print_int(if cond_taken(4) then 1 else 0);  // JE: 1
  print_int(if cond_taken(5) then 1 else 0);  // JNE: 0
  print_int(if cond_taken(6) then 1 else 0);  // JBE: 1
  print_int(if cond_taken(7) then 1 else 0);  // JA: 0
  flags = Mk_Flags(0x01);
  print_int(if cond_taken(2) then 1 else 0);  // JC: 1
  print_int(if cond_taken(3) then 1 else 0)   // JNC: 0
}

// EXPECT:
// 1
// 0
// 1
// 0
// 1
// 0
