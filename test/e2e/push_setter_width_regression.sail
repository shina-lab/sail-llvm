default Order dec

$include <prelude.sail>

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
  if os == 16 then GPR[idx] = 0x1111000000000000 | zero_extend(v)
  else if os == 32 then GPR[idx] = 0x2222000000000000 | zero_extend(v)
  else GPR[idx] = 0x3333000000000000 | v

overload v = {read_gpr, write_gpr}

val choose_size : int -> {16, 32, 64}
function choose_size(mode) = match mode {
  0 => 16,
  1 => 32,
  _ => 64,
}

val push_like_step : (int, int) -> unit
function push_like_step(mode, nbits) = {
  GPR[RSP] = 0x123456789ABCDEF0;
  let sas = choose_size(mode);
  let new_sp = v(sas, RSP) - nbits / 8;
  v(RSP) = new_sp
}

val main : unit -> unit

function main() = {
  push_like_step(0, 16);
  print_bits(GPR[RSP]);
  push_like_step(1, 32);
  print_bits(GPR[RSP]);
  push_like_step(2, 64);
  print_bits(GPR[RSP])
}

// EXPECT:
// 0x111100000000DEEE
// 0x222200009ABCDEEC
// 0x333756789ABCDEE8
