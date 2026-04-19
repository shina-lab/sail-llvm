default Order dec

$include <prelude.sail>

val zero_extend : forall 'n 'm, 'm >= 'n. (implicit('m), bits('n)) -> bits('m)
function zero_extend(m, v) = sail_zero_extend(v, m)

val sub_vec = pure {c: "sub_bits", cpp: "sub_bits", _: "sub_vec"} : forall 'n. (bits('n), bits('n)) -> bits('n)
overload operator - = {sub_vec}

type gpr_idx = range(0, 0)
type qword = bits(64)

let RSP : gpr_idx = 0

register GPR : vector(1, dec, qword) = [0x123456789ABCDEF0]

val read_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) =
  if os == 16 then GPR[idx][15..0]
  else if os == 32 then GPR[idx][31..0]
  else GPR[idx]

val write_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) =
  if os == 16 then GPR[idx] = GPR[idx][63..16] @ v
  else if os == 32 then GPR[idx] = 0x00000000 @ v
  else GPR[idx] = v

overload v = {read_gpr, write_gpr}

val main : unit -> unit
function main() = {
  let sas = 16;
  let sp = v(sas, RSP);
  let sp = sp - zero_extend(sas, 0x02);
  v(RSP) = sp;
  print_bits(GPR[RSP])
}

// EXPECT:
// 0x123456789ABCDEEE
