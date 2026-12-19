default Order dec

$include <prelude.sail>

val words : (bits(32), bits(32)) -> (bits(32), bits(32), bits(32), bits(32))
function words(a, b) = (a, b, 0x12345678, 0x87654321)

function main() -> unit = ()
