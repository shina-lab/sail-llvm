default Order dec
$include <prelude.sail>

val read_imm : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function read_imm(n) = get_slice_int(8 * n, -16, 0)

val show : bool -> unit
function show(short) = {
  let x = read_imm(if short then 2 else 4);
  print_bits(sail_sign_extend(x, 64));
  print_int(signed(x));
  print_int(unsigned(x))
}

val main : unit -> unit
function main() = {
  show(true);
  show(false)
}

// EXPECT:
// 0xFFFFFFFFFFFFFFF0
// -16
// 65520
// 0xFFFFFFFFFFFFFFF0
// -16
// 4294967280
