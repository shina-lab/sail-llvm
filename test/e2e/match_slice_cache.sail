default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let b : bits(32) = 0xDEADBEEF;
  let pos : int = 0;
  print_bits(b[pos + 3 .. pos]);   // b[3..0] = 0xF

  // Match arm binds `pos` to new value, uses a slice in the arm body
  let r : bits(4) = match 16 {
    pos => b[pos + 3 .. pos]   // b[19..16] = 0xD
  };
  print_bits(r);

  // After match, outer pos=0 should still be valid
  print_bits(b[pos + 3 .. pos])   // b[3..0] = 0xF
}

// EXPECT:
// 0xF
// 0xD
// 0xF
