// A polymorphic read must get its width from the receiving parameter,
// before the read's side effects happen (as in sail-x86's OUTS).
default Order dec

$include <prelude.sail>

val read_memory : forall 'm, 'm > 0.
  (implicit('m), bits(64)) -> bits('m)
function read_memory(m, addr) = {
  print_int(m / 8);
  zeros()
}

val read_value : forall 'n, 'n in {8, 16, 32, 64}.
  (implicit('n), bits(64)) -> bits('n)
function read_value(n, addr) = read_memory(addr)

val read_flag : bool -> bits(8)
function read_flag(flag) = 0x00
overload v = {read_flag, read_value}

val out8 : (bits(16), bits(8)) -> unit
val out16 : (bits(16), bits(16)) -> unit
val out32 : (bits(16), bits(32)) -> unit
val widen8 : bits(8) -> bits(64)
val narrow64 : bits(64) -> bits(8)

val take16 : bits(16) -> unit
function take16(value) = ()

val outs : {8, 16, 32} -> unit
function outs(width) = match width {
  8 => out8(0x0080, v(0x0000000000001000)),
  16 => out16(0x0080, v(0x0000000000001000)),
  32 => out32(0x0080, v(0x0000000000001000)),
}

val main : unit -> unit
function main() = {
  out8(0x0080, read_value(0x0000000000001000));
  out16(0x0080, read_value(0x0000000000001000));
  out32(0x0080, read_value(0x0000000000001000));
  outs(8);
  outs(16);
  outs(32);
  take16(v(0x0000000000001000));
  // The extern's result width must not leak into its argument.
  let result : bits(64) = widen8(v(0x0000000000001000));
  let narrow_result : bits(8) = narrow64(v(0x0000000000001000));
  ()
}

// EXPECT:
// 1
// 2
// 4
// 1
// 2
// 4
// 2
// 1
// 8
