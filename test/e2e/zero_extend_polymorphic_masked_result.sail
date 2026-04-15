default Order dec

$include <prelude.sail>
struct Pfx = { ll : range(0, 2) }

struct Writemask('n : Int), 'n > 0 = {
  bits : bits('n),
  zeroing : bit,
}

val evex_vl : Pfx -> {128, 256, 512}
function evex_vl(pfx) = match pfx.ll {
  0 => 128,
  1 => 256,
  _ => 512,
}

val broadcast : forall 'vl 'eb, 'vl in {128, 256, 512} & 'eb in {8, 16, 32, 64}.
  (implicit('vl), bits('eb)) -> bits('vl)
function broadcast(vl, v) = {
  var r : bits('vl) = zeros();
  foreach (i from 0 to ('vl / 'eb - 1)) {
    let lo = i * 'eb;
    r[(lo + 'eb - 1)..lo] = v
  };
  r
}

val evex_wmask : forall 'n, 'n in {1, 2, 4, 8, 16, 32, 64}. (int('n)) -> Writemask('n)
function evex_wmask(n) = struct {
  bits = 0xFFFFFFFFFFFFFFFF[('n - 1)..0],
  zeroing = 0b0,
}

val sel : forall 'n, 'n > 0. (bits('n), bits('n), bit) -> bits('n)
function sel(a, b, m) = if m == 0b1 then b else a

val apply_writemask : forall 'vl 'nm, 'vl > 0 & 'nm > 0 & 'vl >= 'nm & mod('vl, 'nm) == 0.
  (Writemask('nm), bits('vl), bits('vl)) -> bits('vl)
function apply_writemask(wm, result, old_dst) = {
  let mask = wm.bits;
  let base : bits('vl) = old_dst & sign_extend(~(wm.zeroing));
  var r : bits('vl) = zeros();
  foreach (i from 0 to ('nm - 1)) {
    let lo = i * ('vl / 'nm);
    let hi = lo + 'vl / 'nm - 1;
    r[hi..lo] = sel(base[hi..lo], result[hi..lo], mask[i])
  };
  r
}

val main : unit -> unit

function main() -> unit = {
  let pfx = struct { ll = 1 };
  let vl = evex_vl(pfx);
  let out : bits(512) =
    zero_extend(apply_writemask(evex_wmask(vl / 8), broadcast(vl, 0x2f : bits(8)), zeros()));

  print_endline(if out[255..248] == 0x2f then "b31=ok" else "b31=bad");
  print_endline(if out[135..128] == 0x2f then "b16=ok" else "b16=bad");
  print_endline(if out[127..120] == 0x2f then "b15=ok" else "b15=bad");
  print_endline(if out[7..0] == 0x2f then "b0=ok" else "b0=bad");
}

// EXPECT:
// b31=ok
// b16=ok
// b15=ok
// b0=ok
