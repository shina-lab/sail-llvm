default Order dec

$include <prelude.sail>

type qword = bits(64)
type zmmword = bits(512)
type simd_idx = range(0, 0)

enum VLen = { VL128, VL256, VL512 }
struct Prefixes = { vl : VLen, evex_vvvvv : simd_idx }

register ZMM : vector(1, dec, zmmword)

val evex_vl : Prefixes -> {128, 256, 512}
function evex_vl(pfx) = match pfx.vl {
  VL128 => 128,
  VL256 => 256,
  VL512 => 512,
}

val velem8_128 : (bits(128), range(0, 15)) -> bits(8)
function velem8_128(a, i) = get_slice_int(8, unsigned(a), i * 8)

val velem8_256 : (bits(256), range(0, 31)) -> bits(8)
function velem8_256(a, i) = get_slice_int(8, unsigned(a), i * 8)

val velem8_512 : (bits(512), range(0, 63)) -> bits(8)
function velem8_512(a, i) = get_slice_int(8, unsigned(a), i * 8)

val avx_ptestm128 : (range(8, 8), bits(128), bits(128), bit) -> qword
function avx_ptestm128(eb, a, b, neg) = {
  var r : qword = 0x0000000000000000;
  foreach (i from 0 to 15) {
    let nz : bit = if (velem8_128(a, i) & velem8_128(b, i)) == 0x00 then bitzero else bitone;
    r[i] = if nz == neg then bitzero else bitone;
  };
  r
}

val avx_ptestm256 : (range(8, 8), bits(256), bits(256), bit) -> qword
function avx_ptestm256(eb, a, b, neg) = {
  var r : qword = 0x0000000000000000;
  foreach (i from 0 to 31) {
    let nz : bit = if (velem8_256(a, i) & velem8_256(b, i)) == 0x00 then bitzero else bitone;
    r[i] = if nz == neg then bitzero else bitone;
  };
  r
}

val avx_ptestm512 : (range(8, 8), bits(512), bits(512), bit) -> qword
function avx_ptestm512(eb, a, b, neg) = {
  var r : qword = 0x0000000000000000;
  foreach (i from 0 to 63) {
    let nz : bit = if (velem8_512(a, i) & velem8_512(b, i)) == 0x00 then bitzero else bitone;
    r[i] = if nz == neg then bitzero else bitone;
  };
  r
}

overload avx_ptestm = { avx_ptestm128, avx_ptestm256, avx_ptestm512 }

val read_simd : forall 'vl, 'vl in {128, 256, 512}. (implicit('vl), simd_idx) -> bits('vl)
function read_simd(vl, idx) = match vl {
  128 => ZMM[idx][127..0],
  256 => ZMM[idx][255..0],
  512 => ZMM[idx]
}

val src_512 : unit -> zmmword
function src_512() = {
  var r : zmmword = 0xffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffffff;
  r[255..32] = 0x00000000000000000000000000000000000000000000000000000000;
  r
}

val test_runtime_vl : unit -> qword
function test_runtime_vl() = {
  let pfx : Prefixes = struct { vl = VL256, evex_vvvvv = 0 };
  let vl = evex_vl(pfx);
  ZMM[0] = src_512();
  match vl {
    128 => avx_ptestm(8, read_simd(128, pfx.evex_vvvvv), read_simd(128, pfx.evex_vvvvv), bitone),
    256 => avx_ptestm(8, read_simd(256, pfx.evex_vvvvv), read_simd(256, pfx.evex_vvvvv), bitone),
    512 => avx_ptestm(8, read_simd(512, pfx.evex_vvvvv), read_simd(512, pfx.evex_vvvvv), bitone),
  }
}

val main : unit -> unit
function main() = {
  print_bits(test_runtime_vl())
}

// EXPECT:
// 0x00000000FFFFFFF0
