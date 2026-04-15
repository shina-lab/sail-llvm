// Tests that functions returning bitvectors wider than 64 bits
// correctly preserve all bits across function call boundaries.

default Order dec

$include <prelude.sail>
val make_wide : unit -> bits(80)
function make_wide() = {
  let hi : bits(16) = 0xABCD;
  let lo : bits(64) = 0x1234567890ABCDEF;
  hi @ lo
}

val extract_hi16 : bits(80) -> bits(16)
function extract_hi16(v) = v[79..64]

val extract_lo64 : bits(80) -> bits(64) 
function extract_lo64(v) = v[63..0]

val main : unit -> unit

function main() = {
  let w = make_wide();
  let hi = extract_hi16(w);
  let lo = extract_lo64(w);
  print_int(unsigned(hi));  // 0xABCD = 43981
  print_int(unsigned(lo))  // 0x1234567890ABCDEF (signed: 1311768467294899695)
}

// EXPECT:
// 43981
// 1311768467294899695
