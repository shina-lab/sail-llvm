default Order dec
$include <prelude.sail>

val sub_vec = pure {c: "sub_bits", cpp: "sub_bits", _: "sub_vec"} : forall 'n. (bits('n), bits('n)) -> bits('n)
overload operator - = {sub_vec}

val put : forall 'os, 'os in {16, 32, 64}. (implicit('os), int, bits('os)) -> unit
function put(os, dest, x) = print_bits(x)

val get : forall 'os, 'os in {16, 32, 64}. (implicit('os), int) -> bits('os)
function get(os, n) = to_bits(os, n)

val negate : {16, 32, 64} -> unit
function negate(os) = {
  let x = if os == 64 then get(os, 20) else get(os, 12);
  put(os, 1) = zeros() - x
}

val main : unit -> unit
function main() = {
  negate(16);
  negate(32);
  negate(64)
}

// EXPECT:
// 0xFFF4
// 0xFFFFFFF4
// 0xFFFFFFFFFFFFFFEC
