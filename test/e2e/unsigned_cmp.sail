// Sail's explicit unsigned/signed comparison operators: <_u, <=_u,
// >_u, >=_u, <_s, <=_s, >_s, >=_s. Previously fell through to the
// user-function call path and the assembler refused symbols
// containing _ in operator-position names.

default Order dec

$include <prelude.sail>
function ucmp(a : bits(8), b : bits(8)) -> int = {
  if a <_u b then -1
  else if a == b then 0
  else 1
}

function scmp(a : bits(8), b : bits(8)) -> int = {
  if a <_s b then -1
  else if a == b then 0
  else 1
}

val main : unit -> unit

function main() = {
  // unsigned: 0xff > 0x01
  print_int(ucmp(0x05, 0x10));
  print_int(ucmp(0xff, 0x01));
  print_int(ucmp(0xff, 0xff));
  // signed: 0xff = -1, less than 0x01
  print_int(scmp(0xff, 0x01));
  print_int(scmp(0x7f, 0xff));
  print_int(scmp(0x80, 0x7f))
}

// EXPECT:
// -1
// 1
// 0
// -1
// 1
// -1
