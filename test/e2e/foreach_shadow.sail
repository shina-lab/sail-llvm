default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  var i : int = 999;
  var sum : int = 0;
  // foreach i shadows outer var i
  foreach (i from 1 to 5) {
    sum = sum + i
  };
  // After the loop, i should revert to the outer 999
  print_int(sum);   // 15
  print_int(i);     // 999

  // foreach modifies outer sum via closure-like access
  // (sum should retain its final value 15 outside loop)
  print_int(sum + 100)   // 115
}

// EXPECT:
// 15
// 999
// 115
