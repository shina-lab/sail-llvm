// Width-polymorphic rotate. Exercises four related fixes:
//  - shift result type = LHS bitvector width (not the wider operand)
//  - body-inference of polymorphic return types when the declared
//    return is `bits('n)` (no concrete width)
//  - emit-time substitution of the call's return type from the
//    actual definition's type (so the print_bits width arg picks
//    up the body-inferred FBits width)
//  - call type updates pushed back into spec_return_ty after the
//    body is built so further callers see the right type

default Order dec

$include <prelude.sail>
val rotr : forall 'n, 'n in {8, 16, 32}. (bits('n), int) -> bits('n)
function rotr(b, n) =
  (b >> n) | (b << (length(b) - n))

val main : unit -> unit

function main() = {
  print_bits(rotr(0xa5 : bits(8), 4));       // expect 0x5A
  print_bits(rotr(0xabcd : bits(16), 8));    // expect 0xCDAB
  print_bits(rotr(0xdeadbeef : bits(32), 16)); // expect 0xBEEFDEAD
}

// EXPECT:
// 0x5A
// 0xCDAB
// 0xBEEFDEAD
