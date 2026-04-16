default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let b : bits(32) = 0xDEADBEEF;

  // Outer let binds pos to 8
  let pos : int = 8;
  // slice uses pos
  print_bits(b[pos + 3 .. pos]);   // b[11..8] = 0xE

  {
    // Inner let shadows pos
    let pos : int = 16;
    print_bits(b[pos + 3 .. pos])  // b[19..16] = 0xD
  };

  // Outer pos should still be 8
  print_bits(b[pos + 3 .. pos])   // b[11..8] = 0xE
}

// EXPECT:
// 0xE
// 0xD
// 0xE
