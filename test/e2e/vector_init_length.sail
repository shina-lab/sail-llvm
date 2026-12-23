default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let v : vector(4, bits(8)) = vector_init(4, 0xAB);
  print_int(unsigned(v[3]))
}

// EXPECT:
// 171
