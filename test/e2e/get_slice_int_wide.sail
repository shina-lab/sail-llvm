default Order dec
$include <prelude.sail>

val main : unit -> unit
function main() = {
  let n : int = 1311768467463790320;
  let s : bits(72) = get_slice_int(72, n, 0);
  print_bits(s)
}

// EXPECT:
// 0x00123456789ABCDEF0
