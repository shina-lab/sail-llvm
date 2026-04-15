// Tests that a function with many calls to polymorphic externs
// doesn't blow the stack. Each call to mem_load/mem_store needs
// an lbits scratch buffer; without reuse, these accumulate at the
// function entry and create an enormous stack frame.

default Order dec

$include <prelude.sail>
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

// Function with many sequential lbits calls (simulates a dispatch function)
function dispatch(sel : int) -> unit = {
  if sel == 0 then {
    mem_store(0x1000, 64, 0xAAAAAAAAAAAAAAAA);
    let _ : bits(64) = mem_load(0x1000, 64);
    ()
  } else if sel == 1 then {
    mem_store(0x1100, 128, zero_extend(0xBBBBBBBBBBBBBBBB));
    let _ : bits(128) = mem_load(0x1100, 128);
    ()
  } else if sel == 2 then {
    mem_store(0x1200, 64, 0xCCCCCCCCCCCCCCCC);
    let _ : bits(64) = mem_load(0x1200, 64);
    ()
  } else if sel == 3 then {
    mem_store(0x1300, 64, 0xDDDDDDDDDDDDDDDD);
    let _ : bits(64) = mem_load(0x1300, 64);
    ()
  } else {
    mem_store(0x1400, 64, 0xEEEEEEEEEEEEEEEE);
    let _ : bits(64) = mem_load(0x1400, 64);
    ()
  };

  // Verify one value survived
  let v : bits(64) = mem_load(0x1000, 64);
  print_int(unsigned(v[31..0]))  // 0xAAAAAAAA = 2863311530
}

val main : unit -> unit

function main() = {
  dispatch(0)
}

// EXPECT:
// 2863311530
