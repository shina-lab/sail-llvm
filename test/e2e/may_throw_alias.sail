// Regression for the generated C++ header API of a may-throw Sail
// function. The visible-value convenience wrapper currently drops the
// hidden exception channel, so C++ callers cannot observe the throw.

default Order dec

union exception = {
  Fault : int
}

function translate(x : bits(64)) -> bits(64) = {
  if x == 0x1 then throw Fault(77);
  0x1234
}
