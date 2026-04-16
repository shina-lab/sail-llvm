default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let b : bits(32) = 0xDEADBEEF;
  let pos : int = 0;   // fold-cached
  print_bits(b[pos + 3 .. pos]);  // b[3..0] = 0xF

  // foreach iter named `pos` shadows the outer fold-cached pos.
  // Body's `b[pos+3..pos]` must use the iter's runtime value, not
  // the outer's folded 0.
  foreach (pos from 0 to 3) {
    print_bits(b[pos * 4 + 3 .. pos * 4])
  };
  // pos=0 -> b[3..0]  = 0xF
  // pos=1 -> b[7..4]  = 0xE
  // pos=2 -> b[11..8] = 0xE
  // pos=3 -> b[15..12]= 0xB
  // (0xDEADBEEF, low-to-high nibbles: F E E B E D A D)

  // After the loop, pos should revert to outer 0
  print_bits(b[pos + 3 .. pos])   // b[3..0] = 0xF
}

// EXPECT:
// 0xF
// 0xF
// 0xE
// 0xE
// 0xB
// 0xF
