default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  var x : int = 100;
  let r : int = match (5, 10) {
    (x, y) => x + y    // pattern `x` shadows outer var
  };
  print_int(r);    // 15
  print_int(x);    // 100 (outer x unchanged)

  // Match on a register, pattern shadows
  var y : int = 999;
  let r2 : int = match (3, 4) {
    (y, z) => y * z    // pattern y shadows outer var y
  };
  print_int(r2);   // 12
  print_int(y)     // 999
}

// EXPECT:
// 15
// 100
// 12
// 999
