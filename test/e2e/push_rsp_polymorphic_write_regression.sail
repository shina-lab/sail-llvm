// Regression from sail-x86's stack push helper:
// a polymorphic stack-width subtraction feeds `v(RSP) = new_sp`.
// sailc widened `new_sp` to bits(128), specialized write_gpr at os=128,
// and the generated write_gpr body took the impossible fallback arm.

default Order dec

$include <prelude.sail>

val zero_extend : forall 'n 'm, 'm >= 'n. (implicit('m), bits('n)) -> bits('m)
function zero_extend(m, v) = sail_zero_extend(v, m)

val sub_vec = pure {c: "sub_bits", cpp: "sub_bits", _: "sub_vec"} : forall 'n. (bits('n), bits('n)) -> bits('n)
overload operator - = {sub_vec}

type gpr_idx = range(0, 7)
type qword = bits(64)

let RSP : gpr_idx = 4

register GPR : vector(8, dec, qword) = [
  0x1111111111111111,
  0x2222222222222222,
  0x3333333333333333,
  0x4444444444444444,
  0x123456789ABCDEF0,
  0x6666666666666666,
  0x7777777777777777,
  0x8888888888888888
]

val read_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) =
  if os == 16 then GPR[idx][15..0]
  else if os == 32 then GPR[idx][31..0]
  else GPR[idx]

val write_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) =
  if os == 16 then GPR[idx] = GPR[idx][63..16] @ v
  else if os == 32 then GPR[idx] = 0x00000000 @ v
  else if os == 64 then GPR[idx] = v
  else GPR[idx] = 0xDEADBEEFDEADBEEF

overload v = {read_gpr, write_gpr}

val choose_size : int -> {16, 32, 64}
function choose_size(mode) = match mode {
  0 => 16,
  1 => 32,
  _ => 64,
}

val push_like_step : int -> unit
function push_like_step(mode) = {
  GPR[RSP] = 0x123456789ABCDEF0;
  let sas = choose_size(mode);
  let nbytes = if sas == 16 then 0x02 else if sas == 32 then 0x04 else 0x08;
  let amt = zero_extend(sas, nbytes);
  let new_sp = v(sas, RSP) - amt;
  v(RSP) = new_sp
}

val main : unit -> unit

function main() = {
  push_like_step(0);
  print_bits(GPR[RSP]);
  push_like_step(1);
  print_bits(GPR[RSP]);
  push_like_step(2);
  print_bits(GPR[RSP])
}

// EXPECT:
// 0x123456789ABCDEEE
// 0x000000009ABCDEEC
// 0x123456789ABCDEE8
