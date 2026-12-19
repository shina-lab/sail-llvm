default Order dec
$include <prelude.sail>

type code = range(0, 255)
let EVENT : code = 18
let DISPLACEMENT : int = -7
let NEXT = DISPLACEMENT + 1
let BASE = 17
let ENABLED : bool = true
let MASK : bits(64) = 0x8000000000000001

val main : unit -> unit
function main() = print_int(EVENT)

// EXPECT:
// 18
