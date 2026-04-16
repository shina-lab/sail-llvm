default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let 'w = 8;
  let b : bits('w) = 0xFF;
  print_bits(b);    // 0xFF

  let 'w = 16;
  let c : bits('w) = 0xABCD;
  print_bits(c);    // 0xABCD

  // Nested shadowing
  let 'w = 4;
  {
    let d : bits('w) = 0xA;
    print_bits(d);  // 0xA
    {
      let 'w = 12;
      let e : bits('w) = 0xABC;
      print_bits(e) // 0xABC
    };
    // Outer 'w = 4 again
    let f : bits('w) = 0xF;
    print_bits(f)   // 0xF
  };
  // Back to outer 'w = 4
  let g : bits('w) = 0x3;
  print_bits(g)     // 0x3
}

// EXPECT:
// 0xFF
// 0xABCD
// 0xA
// 0xABC
// 0xF
// 0x3
