// Regression: x86 early boot diverges on `83 /4 ib` (`and dx, -4`).
// The relevant Sail shape is:
//   let imm : qword = sign_extend(fetch(1));
// where `fetch` is polymorphic:
//   fetch : forall 'n. int('n) -> bits(8 * 'n)
//
// Current bug: when the `bits(8)` source comes from `fetch(1)`, the
// one-arg `sign_extend` path effectively zero-extends instead of
// sign-extending, so 0xFC becomes 0x00FC and the 16-bit AND below
// incorrectly clears DX to zero.

default Order dec

$include <prelude.sail>
type qword = bits(64)

val fetch : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function fetch(n) = {
  match n {
    1 => 0xfc,
    _ => sail_zeros(8 * n),
  }
}

val main : unit -> unit

function main() = {
  let os = 16;
  let imm : qword = sign_extend(fetch(1));
  let dx : bits(16) = 0xde00;
  print_bits(dx & imm[(os - 1) .. 0])
}

// EXPECT:
// 0xDE00
