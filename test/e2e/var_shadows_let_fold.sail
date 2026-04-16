default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let b : bits(32) = 0xDEADBEEF;

  // Outer let with a foldable rhs populates local_const_int_.
  let pos : int = 0;
  print_bits(b[pos + 3 .. pos]);   // b[3..0] = 0xF

  // Inner `var pos` shadows the outer let. The slice inside the block
  // must use the var's runtime value, not the outer's folded 0.
  {
    var pos : int = 16;
    print_bits(b[pos + 3 .. pos]);   // b[19..16] = 0xD
    pos = 24;
    print_bits(b[pos + 3 .. pos])    // b[27..24] = 0xE
  };

  // Outer pos = 0 still folds correctly after the block
  print_bits(b[pos + 3 .. pos])    // b[3..0] = 0xF
}

// EXPECT:
// 0xF
// 0xD
// 0xE
// 0xF
