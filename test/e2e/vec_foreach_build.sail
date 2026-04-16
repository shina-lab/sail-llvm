default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  // Build a vector where v[i] = i * i
  var v : vector(8, int) = vector_init(0);
  foreach (i from 0 to 7) {
    v[i] = i * i
  };
  print_int(v[0]);
  print_int(v[3]);
  print_int(v[7])
}

// EXPECT:
// 0
// 9
// 49
