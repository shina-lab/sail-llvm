default Order dec
$include <prelude.sail>

val pack : forall 'n, 'n > 0. int('n) -> bits(8 * 'n)
function pack(n) = {
  let 'count = n;
  var bytes : vector('count, bits(8)) = vector_init(count, 0x00);
  bytes[count - 1] = 0x12;
  from_bytes_le(bytes)
}

val main : unit -> unit
function main() = {
  print_int(unsigned(pack(2)));
  print_int(unsigned(pack(4)))
}

// EXPECT:
// 4608
// 301989888
