// Regression for the generated C++ header API of a may-throw Sail
// function. The visible-value convenience wrapper currently drops the
// hidden exception channel, so C++ callers cannot observe the throw.

default Order dec

$include <prelude.sail>
union exception = {
  Fault : int
}

function translate(x : bits(64)) -> bits(64) = {
  if x == 0x0000000000000001 then throw Fault(77);
  0x0000000000001234
}
