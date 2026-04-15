// Test that a bounded-set parameter correctly propagates through a
// function that does integer division. Specifically tests that
// the 64-bit path of a {16,32,64} dispatch doesn't accidentally
// use the 32-bit specialization.

default Order dec

$include <prelude.sail>
union exception = { Fault : (int, int) }

register GPR : vector(16, bits(64))
register result_os : int

let RAX : int = 0
let RDX : int = 2
let RCX : int = 1

val v_read : forall 'os, 'os in {16, 32, 64}. (implicit('os), int) -> bits('os)
function v_read(os, idx) = GPR[idx][(os - 1) .. 0]

val exec_div : forall 'os, 'os in {16, 32, 64}. (implicit('os), bits('os)) -> unit
function exec_div(os, src) = {
  result_os = os;
  let divisor = unsigned(src);
  if divisor == 0 then throw(Fault(0, 0));
  let dividend = unsigned(v_read(os, RDX) @ v_read(os, RAX));
  let quotient = dividend / divisor;
  let remainder = dividend - quotient * divisor;
  if quotient >= pow2(os) then throw(Fault(0, 0));
  GPR[RAX] = zero_extend(to_bits(os, quotient));
  GPR[RDX] = zero_extend(to_bits(os, remainder))
}

val dispatch : (int, {16, 32, 64}) -> unit
function dispatch(reg_field, os) = {
  if reg_field == 0 then {
    // TEST path (dummy — just to have the sign_extend pattern)
    let _imm : bits(64) = sail_zeros(64);
    ()
  } else {
    let x = v_read(os, RCX);
    exec_div(x)
  }
}

val get_os : bool -> {16, 32, 64}
function get_os(wide) = if wide then 64 else 32

val main : unit -> unit

function main() -> unit = {
  // RAX = 0x1c200 (115200), RDX = 0, RCX = 0x2580 (9600)
  GPR[RAX] = 0x000000000001c200;
  GPR[RDX] = 0x0000000000000000;
  GPR[RCX] = 0x0000000000002580;
  result_os = 0;

  let os = get_os(true);  // should be 64
  try {
    dispatch(6, os)
  } catch {
    Fault(_, _) => { print_int(999); () }  // should NOT fault
  };

  print_int(result_os);                     // must be 64
  print_int(unsigned(GPR[RAX]));            // must be 12
  print_int(unsigned(GPR[RDX]))             // must be 0
}

// EXPECT:
// 64
// 12
// 0
