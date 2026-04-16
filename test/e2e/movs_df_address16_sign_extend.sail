// Reproducer from sail-x86 DOS boot: a runtime `{16,32,64}` address size
// feeds a partial-register read/write pair
//   let src_off : bits(64) = zero_extend(v(asz, RSI));
//   v(RSI) = (src_off - 2)[asz - 1 .. 0];
// in the `DF=1`, 16-bit-address-size string-move path.
//
// sailc sign-extends the 16-bit writeback and clobbers the upper 48 bits,
// producing `0xFFFF_FFFF_FFFF_FFFE` instead of preserving the existing
// upper bits and writing only `...FFFE`.

default Order dec

$include <prelude.sail>
type qword = bits(64)
type gpr_idx = range(0, 15)

let RSI : gpr_idx = 6

register GPR : vector(16, dec, qword) = [
  0x0000000000000000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000,
  0x1111222233330000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000,
  0x0000000000000000, 0x0000000000000000
]

register AD : bit = 0b0

function addrsize() -> {16, 32, 64} =
  if AD == 0b1 then 32 else 16

val read_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx) -> bits('os)
function read_gpr(os, idx) = match os {
  16 => GPR[idx][15..0],
  32 => GPR[idx][31..0],
  64 => GPR[idx]
}

val write_gpr : forall 'os, 'os in {16, 32, 64}. (implicit('os), gpr_idx, bits('os)) -> unit
function write_gpr(os, idx, v) = match os {
  16 => GPR[idx] = GPR[idx][63..16] @ v,
  32 => GPR[idx] = zero_extend(v),
  64 => GPR[idx] = v
}

overload v = {read_gpr, write_gpr}

val main : unit -> unit

function main() = {
  let asz = addrsize();
  let src_off : qword = zero_extend(v(asz, RSI));
  v(RSI) = (src_off - 2)[asz - 1 .. 0];
  print_bits(GPR[RSI])
}

// EXPECT:
// 0x111122223333FFFE
