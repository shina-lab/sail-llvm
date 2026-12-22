default Order dec
$include <prelude.sail>

register acc : bits(80) = 0x00000000000000000000
register wide : bits(512)

val widen : bits(64) -> bits(80)

val replace_low : (bool, bits(512), bits(64)) -> bits(512)
function replace_low(keep, x, low) =
  if keep then x else x[511..64] @ low

val main : unit -> unit
function main() = print_int(unsigned(acc[79..64]))

// EXPECT:
// 4660
