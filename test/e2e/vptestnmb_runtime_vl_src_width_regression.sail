default Order dec

$include <prelude.sail>

type qword = bits(64)

register FLAG : bit

val choose_vl : bit -> range(128, 512)
function choose_vl(b) = if b == bitzero then 256 else 512

val read_simd : forall 'vl, 'vl in {128, 256, 512}. implicit('vl) -> bits('vl)
function read_simd(vl) = match vl {
  128 => 0x00000000000000000000000000000000,
  256 => 0xffffffffffffffffffffffffffffffff @ 0x00000000000000000000000000000000,
  512 => zeros()
}

val evex_src : forall 'vl, 'vl in {128, 256, 512}. implicit('vl) -> bits('vl)
function evex_src(vl) = match vl {
  128 => 0x00000000000000000000000000000000,
  256 => 0xffffffffffffffffffffffffffffffff @ 0x00000000000000000000000000000000,
  512 => zeros()
}

function byte_nonzero(x : bits(8)) -> bit =
  x[0] | x[1] | x[2] | x[3] | x[4] | x[5] | x[6] | x[7]

val avx_ptestm8 : forall 'vl, 'vl in {128, 256, 512}.
  (bits('vl), bits('vl), bit) -> qword
function avx_ptestm8(a, b, neg) = {
  var r : qword = zeros();
  foreach (i from 0 to ('vl / 8 - 1)) {
    let lo = i * 8;
    let ax : bits(8) = a[(lo + 7)..lo];
    let bx : bits(8) = b[(lo + 7)..lo];
    r[i] = byte_nonzero(ax & bx) ^ neg;
  };
  r
}

function main() -> unit = {
  FLAG = bitzero;
  let vl = choose_vl(FLAG);
  let src1 = read_simd(vl);
  let src2 = evex_src(vl);
  let k_mask : qword = avx_ptestm8(src1, src2, bitzero);
  print_bits(k_mask);
}

// EXPECT:
// 0x00000000FFFF0000
