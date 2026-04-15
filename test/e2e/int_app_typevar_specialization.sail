// Regression for call-site specialization of explicit `int('n)` parameters.
// `extract_elem` returns `bits('eb)` where `'eb` is bound by the explicit
// `int('eb)` argument. The caller used to ignore the `App("int")` shape when
// building specialization bindings, so `extract_elem(8, ...)` could be
// specialized as if it returned the full container width.

default Order dec

$include <prelude.sail>
enum ElemOp = { Need8 }

val extract_elem : forall 'vl 'eb, 'vl > 0 & 'eb > 0 & 'vl >= 'eb.
  (int('eb), bits('vl), nat) -> bits('eb)
function extract_elem(eb, v, i) = (v >> (i * eb))[('eb - 1) .. 0]

val elem_op : forall 'eb, 'eb in {8, 16, 32, 64}.
  (ElemOp, bits('eb), bits('eb)) -> bits('eb)
function elem_op(op, a, b) = match op {
  Need8 => { assert('eb == 8, "elem_op must stay byte-wide"); a ^ b }
}

val apply_elem_op : forall 'vl 'eb, 'vl in {64} & 'eb in {8, 16, 32, 64}.
  (ElemOp, int('eb), bits('vl), bits('vl)) -> bits('vl)
function apply_elem_op(op, eb, a, b) = {
  var r : bits('vl) = zeros();
  foreach (i from 0 to ('vl / 'eb - 1)) {
    let lo = i * 'eb;
    r[(lo + 'eb - 1)..lo] = elem_op(op, extract_elem(eb, a, i), extract_elem(eb, b, i))
  };
  r
}

val main : unit -> unit

function main() = {
  let r : bits(64) = apply_elem_op(Need8, 8, 0x1122334455667788, 0x0102030405060708);
  print_endline(hex_str(unsigned(r)))
}

// EXPECT:
// 0x1020304050607080
