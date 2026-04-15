// Mock x86 page table entry decoder. A 64-bit bitfield with five
// boolean flag fields plus a 40-bit page frame number field, then
// a string-builder that turns each present flag into a one-letter
// abbreviation. Real-world bitfield + bool comparison + string
// concat shape that sail-x86's MMU code uses.

default Order dec

$include <prelude.sail>
bitfield PTE : bits(64) = {
  present  : 0..0,
  writable : 1..1,
  user     : 2..2,
  accessed : 5..5,
  dirty    : 6..6,
  pfn      : 51..12
}

function describe_pte(p : PTE) -> string = {
  let p_str = if p.present  == 0b1 then "P" else "-";
  let w_str = if p.writable == 0b1 then "W" else "-";
  let u_str = if p.user     == 0b1 then "U" else "-";
  let a_str = if p.accessed == 0b1 then "A" else "-";
  let d_str = if p.dirty    == 0b1 then "D" else "-";
  p_str ^ w_str ^ u_str ^ a_str ^ d_str
}

val main : unit -> unit

function main() = {
  print_endline(describe_pte(Mk_PTE(0x0000000000000027)));   // PWUA-
  print_endline(describe_pte(Mk_PTE(0x0000000000000001)));   // P----
  print_endline(describe_pte(Mk_PTE(0x0000000000000000)));   // -----
  print_endline(describe_pte(Mk_PTE(0x0000000000000067)))    // PWUAD
}

// EXPECT:
// PWUA-
// P----
// -----
// PWUAD
