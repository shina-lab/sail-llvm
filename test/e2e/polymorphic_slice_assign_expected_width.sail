default Order dec

$include <prelude.sail>
enum ElemOp = { Need8 }

// Regression: lowering the RHS of `r[(lo + 'eb - 1)..lo] = ...` used the
// whole vector type as the expected type instead of the slice width. That
// specialized `elem_op` below as if `'eb == 256`, tripping the assertion.
val extract_elem : forall 'vl 'eb, 'vl > 0 & 'eb > 0 & 'vl >= 'eb.
  (int('eb), bits('vl), nat) -> bits('eb)
function extract_elem(eb, v, i) = (v >> (i * eb))[('eb - 1) .. 0]

val elem_op : forall 'eb, 'eb in {8, 16, 32, 64, 128}.
  (ElemOp, bits('eb), bits('eb)) -> bits('eb)
function elem_op(op, a, b) = match op {
  Need8 => { assert('eb == 8, "elem_op must stay byte-wide"); a }
}

val packedish : forall 'vl 'eb, 'vl in {256} & 'eb in {8, 16, 32, 64, 128}.
  (ElemOp, int('eb), bits('vl), bits('vl)) -> bits('vl)
function packedish(op, eb, a, b) = {
  var r : bits('vl) = zeros();
  foreach (i from 0 to ('vl / 'eb - 1)) {
    let lo = i * 'eb;
    r[(lo + 'eb - 1)..lo] =
      elem_op(op, extract_elem(eb, a, i), extract_elem(eb, b, i))
  };
  r
}

val main : unit -> unit

function main() = {
  let half : bits(128) = 0x00112233445566778899AABBCCDDEEFF;
  let a : bits(256) = half @ half;
  let z : bits(256) = zeros();
  let r : bits(256) = packedish(Need8, 8, a, z);
  print_int(unsigned(r[63..0]));
  print_int(unsigned(r[127..64]));
  print_int(unsigned(r[191..128]));
  print_int(unsigned(r[255..192]))
}

// EXPECT:
// -8603657889541918977
// 4822678189205111
// -8603657889541918977
// 4822678189205111
