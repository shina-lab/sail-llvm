default Order dec

$include <prelude.sail>

val exec_bzhi : ({32, 64}, bits(64), bits(64)) -> bits(64)
function exec_bzhi(os, src1_64, src2_64) = {
  let src1 : bits('n) = match os {
    32 => src1_64[31..0],
    64 => src1_64,
  };
  let src2 : bits('n) = match os {
    32 => src2_64[31..0],
    64 => src2_64,
  };
  let index : range(0, 255) = unsigned(src2[7..0]);
  let clamped : range(0, 64) = if index > os then os else index;
  let shift_amt = os - clamped;
  let result = (src1 << shift_amt) >> shift_amt;
  zero_extend(result)
}

function main() -> unit = {
  print_bits(exec_bzhi(32, 0x00000000ffffffff, 0x0000000000000004));
  print_bits(exec_bzhi(64, 0xffffffffffffffff, 0x0000000000000004));
}

// EXPECT:
// 0x000000000000000F
// 0x000000000000000F
