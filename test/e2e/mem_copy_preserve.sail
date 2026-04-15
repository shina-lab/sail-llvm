// Tests that memory write and read back preserves data correctly,
// simulating the PUSHAL/rep movsl/POPAD pattern that fails in x86 boot.
// Writes values to memory, copies them with a loop, then reads back.

default Order dec

$include <prelude.sail>
val mem_store : forall 'n, 'n > 0. (bits(64), int('n), bits('n)) -> unit
val mem_load : forall 'n, 'n > 0. (bits(64), int('n)) -> bits('n)

val main : unit -> unit

function main() = {
  // Simulate PUSHAL: write 8 x 32-bit values to stack
  let base : bits(64) = 0x0000000000001000;
  mem_store(base + 0x00, 32, 0xAAAAAAAA); // EDI
  mem_store(base + 0x04, 32, 0xBBBBBBBB); // ESI
  mem_store(base + 0x08, 32, 0xCCCCCCCC); // EBP
  mem_store(base + 0x0C, 32, 0xDDDDDDDD); // ESP (skip)
  mem_store(base + 0x10, 32, 0x00003838); // EBX <-- the critical value
  mem_store(base + 0x14, 32, 0xEEEEEEEE); // EDX
  mem_store(base + 0x18, 32, 0xFFFFFFFF); // ECX
  mem_store(base + 0x1C, 32, 0x11111111); // EAX

  // Simulate rep movsl: copy 8 dwords from source to destination
  let dst : bits(64) = 0x0000000000002000;
  var i : int = 0;
  while i < 8 do {
    let offset : bits(64) = zero_extend(to_bits(32, i * 4));
    let v : bits(32) = mem_load(base + offset, 32);
    mem_store(dst + offset, 32, v);
    i = i + 1;
  };

  // Simulate POPAD: read back EBX (5th value, offset 0x10)
  let ebx_val : bits(32) = mem_load(dst + 0x10, 32);
  print_int(unsigned(ebx_val));  // Should be 0x3838 = 14392

  // Also verify other values survived the copy
  let edi_val : bits(32) = mem_load(dst + 0x00, 32);
  print_int(unsigned(edi_val));  // 0xAAAAAAAA = 2863311530

  let eax_val : bits(32) = mem_load(dst + 0x1C, 32);
  print_int(unsigned(eax_val))   // 0x11111111 = 286331153
}

// EXPECT:
// 14392
// 2863311530
// 286331153
