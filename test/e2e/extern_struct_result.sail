default Order dec

$include <prelude.sail>

struct small_result = { r : bits(32), flags : bits(6) }
struct payload = { r : bits(80) }
struct wide_result = { data : payload, flags : bits(7) }

val compute : bits(32) -> small_result
val echo_wide : bits(80) -> wide_result

val execute : bits(32) -> bool
function execute(x) = {
  let a = compute(x);
  let b = echo_wide(0x123456789ABC @ a.r);
  a.flags == 0b101001 & b.flags == 0b1000011 & b.data.r == 0x123456789ABC89ABCDEF
}

function main() -> unit = ()
