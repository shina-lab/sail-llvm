default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let bytes : vector(4, bits(8)) = to_bytes_le(4, 0x1234ABCD);
  print_int(unsigned(bytes[0]));
  print_int(unsigned(bytes[3]));
  let x : bits(32) = from_bytes_le(bytes);
  print_int(unsigned(x))
}

// EXPECT:
// 205
// 18
// 305441741
