default Order dec
$include <prelude.sail>

val zeros : forall 'n, 'n >= 0. implicit('n) -> bits('n)
function zeros(n) = sail_zeros(n)

val sub_vec = pure {c: "sub_bits", cpp: "sub_bits", _: "sub_vec"} : forall 'n. (bits('n), bits('n)) -> bits('n)
overload operator - = {sub_vec}

val put : forall 'os, 'os in {16, 32, 64}. (implicit('os), int, bits('os)) -> unit
function put(os, dest, x) = print_bits(x)

val get : forall 'os, 'os in {16, 32, 64}. (implicit('os), int) -> bits('os)
function get(os, n) = get_slice_int(os, n, 0)

val negate_word : {16, 32, 64} -> unit
function negate_word(os) = {
  let x = if os == 64 then get(os, 20) else get(os, 12);
  put(os, 1) = zeros() - x
}

val main : unit -> unit
function main() = {
  negate_word(16);
  negate_word(32);
  negate_word(64)
}

// EXPECT:
// 0xFFF4
// 0xFFFFFFF4
// 0xFFFFFFFFFFFFFFEC
