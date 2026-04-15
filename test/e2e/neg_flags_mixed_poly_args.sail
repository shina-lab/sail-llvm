default Order dec

$include <prelude.sail>
register CF : bit
register PF : bit
register AF : bit
register ZF : bit
register SF : bit
register OF : bit

val compute_PF : bits(8) -> bit
function compute_PF(val8) = {
  let r4 : bits(4) = val8[7..4] ^ val8[3..0];
  let r2 : bits(2) = r4[3..2] ^ r4[1..0];
  let r1 : bits(1) = r2[1] ^ r2[0];
  (~(r1))[0]
}

val update_SF_ZF_PF : forall 'n, 'n >= 8. bits('n) -> unit
function update_SF_ZF_PF(result) = {
  SF = result['n - 1];
  let zf_wide : bits('n + 1) = (0b0 @ result) - 1;
  ZF = zf_wide['n];
  PF = compute_PF(result[7..0])
}

val update_flags_sub : forall 'n, 'n >= 8. (bits('n), bits('n), bits('n)) -> unit
function update_flags_sub(result, a, b) = {
  let cf_wide : bits('n + 1) = (0b0 @ a) - (0b0 @ b);
  CF = cf_wide['n];
  OF = ((a['n - 1 .. 'n - 1] ^ b['n - 1 .. 'n - 1]) & (result['n - 1 .. 'n - 1] ^ a['n - 1 .. 'n - 1]))[0];
  let af_wide : bits(5) = (0b0 @ a[3..0]) - (0b0 @ b[3..0]);
  AF = af_wide[4];
  update_SF_ZF_PF(result)
}

val main : unit -> unit

function main() = {
  let x : bits(32) = 0xfffffff8;
  update_flags_sub(zeros() - x, zeros(), x);
  print_endline(if SF == 0b1 then "sf=1" else "sf=0");
  print_endline(if ZF == 0b1 then "zf=1" else "zf=0");
  print_endline(if CF == 0b1 then "cf=1" else "cf=0");
  print_endline(if OF == 0b1 then "of=1" else "of=0")
}

// EXPECT:
// sf=0
// zf=0
// cf=1
// of=0
