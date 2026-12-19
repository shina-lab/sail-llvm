// Regression for the generated C++ header API of a may-throw Sail
// function. The wrapper must preserve the tag and each payload field.

default Order dec

$include <prelude.sail>
union exception = {
  Single : int,
  Fault : (int, bits(32))
}

function translate(x : bits(64)) -> bits(64) = {
  if x == 0x0000000000000001 then throw Fault(77, 0x00000009);
  if x == 0x0000000000000002 then throw Fault(-pow2(80), 0x00000000);
  if x == 0x0000000000000003 then throw Single(pow2(80) + 7);
  0x0000000000001234
}
